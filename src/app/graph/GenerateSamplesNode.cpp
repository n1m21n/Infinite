// Generate Samples. See GenerateSamplesNode.h.
#include "app/graph/GenerateSamplesNode.h"
#include "audio/RootPitch.h"
#include "app/graph/LearningLog.h"
#include "app/graph/GenerateSamplesCritic.inc"
#include "app/graph/UserStyle.h"

#include "app/graph/OfflineGraph.h"
#include "app/graph/RoleCritic.h"
#include "audio/AudioFileWriter.h"
#include "core/AudioSummary.h"
#include "core/Patch.h"
#include "core/INode.h"
#include "audio/MusicTime.h"
#include "core/Transport.h"
#include "platform/Platform.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <random>
#include <thread>

namespace
{
   constexpr double kRate = 48000.0;
   constexpr int kMaxRedraws = 2;
   constexpr double kTargetLufs = -14.0;
   constexpr double kCeilingDb = -1.0;  // true peak
   constexpr double kSilentLufs = -50.0;

   int SnapBars(int bars)
   {
      return bars <= 1 ? 1 : bars <= 2 ? 2 : bars <= 4 ? 4 : 8;
   }
}

struct GenerateSamplesNode::Job
{
   SampleStyles::Recipe recipe; // as asked; attempts move only the seed
   int attempt = 0;
   bool pinned = false; // one attempt, lenient gate
   // The attempt the critic liked most so far, kept if none settles.
   float bestP = -1.0f;
   int bestAttempt = -1, bestBar = 0, bestRoot = 0, bestScale = 0;
   float bestBpm = 0.0f;
   std::vector<float> bestL, bestR;
   std::vector<std::string> bestPicks;
   int barFrames = 0;
   int prerollBars = 0;
   std::unique_ptr<app::OfflineGraph> graph;
   std::thread worker;
   std::atomic<bool> cancel { false };
   std::atomic<bool> done { false };
   std::atomic<float> progress { 0.0f };
   bool rendered = false;
   std::vector<float> left, right;

   void Join()
   {
      if (worker.joinable())
         worker.join();
   }
   ~Job()
   {
      cancel.store(true);
      Join();
   }
};

GenerateSamplesNode::GenerateSamplesNode()
{
   loop = true;
}

GenerateSamplesNode::~GenerateSamplesNode()
{
   LearningLog::TakeDeleted(this);
}

SampleStyles::Recipe GenerateSamplesNode::CurrentRecipe() const
{
   SampleStyles::Recipe r;
   r.style = SampleStyles::At(card >= 0 ? card % SampleStyles::Count() : (int)(seed % SampleStyles::Count())).id;
   r.seed = (uint32_t)std::max(0, seed);
   r.variation = variation;
   r.bars = SnapBars(bars);
   if (followTransport)
      r.bpm = Transport::Instance().Tempo();
   if (followScale)
   {
      r.key = Transport::Instance().Key();
      r.scale = Transport::Instance().Scale();
   }
   r.part = (SampleStyles::Part)std::clamp(part, 0, (int)SampleStyles::Part::Count - 1);
   r.personal = true;
   r.tone = tone;
   r.energy = energy;
   r.space = space;
   r.mood = mood;
   return r;
}

GenerateSamplesNode::State GenerateSamplesNode::GetState() const
{
   if (mJob)
      return State::Generating;
   if (mFailed)
      return State::Failed;
   if (!mHasSample)
      return State::Empty;
   const SampleStyles::Recipe r = CurrentRecipe();
   const bool same = r.style == mMade.style && r.seed == mMade.seed && std::fabs(r.variation - mMade.variation) < 1e-4f &&
                     r.bars == mMade.bars && std::fabs(r.bpm - mMade.bpm) < 0.01f && r.key == mMade.key &&
                     r.scale == mMade.scale && r.part == mMade.part && r.tone == mMade.tone &&
                     r.energy == mMade.energy && r.space == mMade.space && r.mood == mMade.mood;
   return same ? State::Ready : State::Stale;
}

float GenerateSamplesNode::Progress() const
{
   return mJob ? mJob->progress.load(std::memory_order_relaxed) : 0.0f;
}

void GenerateSamplesNode::RollSeed()
{
   std::random_device rd;
   keepSeed = false;
   seed = (int)(rd() % 100000u); // hidden: only so a reopened patch renders the same loop
   // The card is drawn once, here, so a reopened patch keeps its style however taste has moved since.
   card = UserStyle::DrawCard(std::clamp(part, 0, (int)SampleStyles::Part::Count - 1), (double)(rd() % 1000000u) / 1000000.0, SampleStyles::Count());
   UserStyle::NoteGenerate(std::clamp(part, 0, (int)SampleStyles::Part::Count - 1), card);
}

void GenerateSamplesNode::Cancel()
{
   mJob.reset(); // cancels and joins
}

void GenerateSamplesNode::Generate(bool pinned)
{
   Cancel();
   mFailed = false;
   mJob = std::make_unique<Job>();
   mJob->recipe = CurrentRecipe();
   mJob->pinned = pinned || keepSeed;
   if (!StartAttempt(0))
   {
      mJob.reset();
      mFailed = true;
   }
}

// Build and prepare on this (the main) thread, render on a worker.
bool GenerateSamplesNode::StartAttempt(int attempt)
{
   Job& job = *mJob;
   job.attempt = attempt;
   SampleStyles::Recipe r = job.recipe;
   r.seed += (uint32_t)attempt * 7919u; // a redraw: the same card, another seed
   const SampleStyles::Compiled c = SampleStyles::Compile(r);
   if (!c.error.empty())
      return false;
   Patch::Data data;
   std::string err;
   if (!Patch::ReadText(c.patch, data, err))
      return false;
   job.graph = std::make_unique<app::OfflineGraph>();
   if (!job.graph->Build(data, c.tap))
      return false;
   for (const app::OfflineGraph::Motion& m : c.motions)
      job.graph->AddMotion(m);
   if (!job.graph->Prepare(kRate))
      return false;
   madeBpm = c.bpm;
   madeRoot = c.root;
   madeScale = c.scale;
   madePicks = c.picks;

   // A pre-roll of one drum pattern (2 bars; 1 for a 1-bar loop) renders
   // first and is dropped: the loop then starts with the reverb and release
   // tails a loop playing round would have, so the seam does not click in.
   job.barFrames = (int)std::lround(4.0 * 60.0 / std::max(20.0f, c.bpm) * kRate);
   job.prerollBars = PrerollBars(r.bars);
   const int frames = job.barFrames * (r.bars + job.prerollBars);
   job.done.store(false);
   job.progress.store(0.0f);
   Job* jp = &job;
   job.worker = std::thread([jp, frames] {
      jp->rendered = jp->graph->Render(frames, jp->left, jp->right, &jp->cancel, &jp->progress);
      jp->done.store(true, std::memory_order_release);
   });
   return true;
}

// The render is back: gate it, normalise it, hand it to the player.
void GenerateSamplesNode::Finish()
{
   Job& job = *mJob;
   job.Join();
   job.graph.reset();
   if (!job.rendered)
   {
      mJob.reset();
      return;
   }
   const int from = job.barFrames * job.prerollBars;
   int frames = job.barFrames * job.recipe.bars;
   const bool mastered = Master((int)job.recipe.part, job.left.data() + from, job.right.data() + from, frames, mLoopL, mLoopR, job.pinned);
   // The role critic: a take that does not sound enough like the part asked for is redrawn, and the best one heard is kept.
   float heard = -1.0f;
   const bool settled = mastered && (job.pinned || RoleCritic::Accept(SampleStyles::PartName(job.recipe.part), mLoopL.data(), mLoopR.data(), frames, kRate, &heard));
   if (mastered && !settled && heard > job.bestP)
   {
      job.bestP = heard;
      job.bestAttempt = job.attempt;
      job.bestBar = job.barFrames;
      job.bestL = mLoopL;
      job.bestR = mLoopR;
      job.bestBpm = madeBpm;
      job.bestRoot = madeRoot;
      job.bestScale = madeScale;
      job.bestPicks = madePicks;
   }
   if (!settled && !job.pinned && job.attempt < kMaxRedraws && StartAttempt(job.attempt + 1))
      return;
   if (!settled)
   {
      if (job.bestAttempt < 0)
      {
         mJob.reset();
         mFailed = true;
         return;
      }
      job.attempt = job.bestAttempt;
      frames = job.bestBar * job.recipe.bars;
      mLoopL = std::move(job.bestL);
      mLoopR = std::move(job.bestR);
      madeBpm = job.bestBpm;
      madeRoot = job.bestRoot;
      madeScale = job.bestScale;
      madePicks = std::move(job.bestPicks);
   }
   auto* buf = new Platform::SampleBuffer();
   buf->channels = 2;
   buf->numFrames = frames;
   buf->sampleRate = kRate;
   buf->channelData.resize((size_t)frames * 2);
   for (int i = 0; i < frames; i++)
   {
      buf->channelData[i] = mLoopL[i];
      buf->channelData[(size_t)frames + i] = mLoopR[i];
   }

   const SampleStyles::Recipe made = job.recipe;
   const int attempt = job.attempt;
   mJob.reset();
   mMade = made;
   mMadeAttempt = attempt;
   // Not a new take: a reopened patch rendering its saved take again, or a take brought over from the Sample studio
   // (kept there already).
   if (!mRestoreRange && !keepSeed)
      LearningLog::TakeMade(this, made, attempt, madeBpm, madeRoot, madeScale, &madePicks);
   FinishBuffer(buf, MadeLabel(), "", "generated");
   if (mRestoreRange)
   {
      start = mSavedStart;
      end = mSavedEnd;
      position = mSavedPosition;
      mRestoreRange = false;
   }
   mHasSample = true;
   mGenerated = true;
   mGenVersion = kGeneratorVersion;
}

bool GenerateSamplesNode::Master(int part, const float* l, const float* r, int frames, std::vector<float>& outL, std::vector<float>& outR,
                                 bool lenient)
{
   AudioSummary::Analyzer an(kRate);
   an.Push(l, r, frames);
   const AudioSummary::Result s = an.Finish();
   const double rms = std::sqrt(0.5 * (s.rms[0] * s.rms[0] + s.rms[1] * s.rms[1]));
   const bool finite = s.nonFiniteFrames == 0;
   const bool silent = !(s.integratedLufs > kSilentLufs); // NaN for silence
   const bool flat = rms > 0.0 && s.samplePeak / rms < 1.2; // DC or a stuck square, not music
   const bool specOk = SampleCriticData::VerifyAudioSpectrum(part, s.bandPower, s.samplePeak, rms, s.silenceRatio, s.correlation);
   if (!finite || silent || (!lenient && (flat || !specOk)))
      return false;
   // -14 LUFS, then held under a -1 dBTP ceiling.
   double gain = std::pow(10.0, (kTargetLufs - s.integratedLufs) / 20.0);
   const double ceiling = std::pow(10.0, kCeilingDb / 20.0);
   if (s.truePeak * gain > ceiling)
      gain = ceiling / s.truePeak;
   outL.assign(l, l + frames);
   outR.assign(r, r + frames);
   for (int i = 0; i < frames; i++)
   {
      outL[i] *= (float)gain;
      outR[i] *= (float)gain;
   }
   return true;
}

std::string GenerateSamplesNode::Label(const SampleStyles::Recipe& r, int root, int scale)
{
   static const char* kRoots[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
   std::string s = SampleStyles::PartName(r.part);
   s += " " + std::to_string(r.seed);
   // Drums and percussion have no key.
   using P = SampleStyles::Part;
   if (r.part != P::Drums && r.part != P::Percussion && r.part != P::Fx && r.part != P::Foley && r.part != P::Kicks &&
       r.part != P::Snares && r.part != P::Hats && r.part != P::Toms)
      s += std::string(", ") + kRoots[((root % 12) + 12) % 12] + " " + MusicTime::ScaleTable(scale).name;
   return s;
}

SampleStyles::Recipe GenerateSamplesNode::MadeRecipe() const
{
   SampleStyles::Recipe r = mMade;
   r.seed += (uint32_t)mMadeAttempt * 7919u;
   return r;
}

std::string GenerateSamplesNode::MadeLabel() const
{
   return Label(mMade, madeRoot, madeScale);
}

std::string GenerateSamplesNode::ExportName() const
{
   std::string name = "generated " + MadeLabel();
   for (char& ch : name)
      ch = std::isalnum((unsigned char)ch) ? ch : ch == '#' ? 's' : '-';
   name.erase(std::unique(name.begin(), name.end(), [](char a, char b) { return a == '-' && b == '-'; }), name.end());
   return name + ".wav";
}

bool GenerateSamplesNode::ExportWav(const std::string& path) const
{
   if (mLoopL.empty() || path.empty())
      return false;
   UserStyle::NoteKept(); // a loop worth taking away landed
   LearningLog::TakeKept(this, "export", mLoopL.data(), mLoopR.data(), (int)mLoopL.size(), kRate);
   std::vector<float> inter(mLoopL.size() * 2);
   for (size_t i = 0; i < mLoopL.size(); i++)
   {
      inter[i * 2] = mLoopL[i];
      inter[i * 2 + 1] = mLoopR[i];
   }
   return AudioRecordings::WriteWav(path, inter.data(), (int)mLoopL.size(), kRate, 2);
}

bool GenerateSamplesNode::MakeInstrument(const std::string& path, SamplerNode& out, std::string& said) const
{
   if (!ExportWav(path) || !out.LoadFile(path))
      return false;
   std::vector<float> mono(mLoopL.size());
   for (size_t i = 0; i < mono.size(); i++)
      mono[i] = 0.5f * (mLoopL[i] + mLoopR[i]);
   const RootPitch::Result r = RootPitch::Analyse(mono, kRate);
   if (!r.found)
   {
      said = "no single note in it, loaded untuned";
      return true;
   }
   const double shift = RootPitch::ShiftToC(r.midi);
   out.pitch = (float)std::lround(shift);
   out.finetune = (float)(100.0 * (shift - std::lround(shift)));
   out.start = (float)r.start / (float)mono.size();
   out.end = (float)r.end / (float)mono.size();
   out.position = out.start;
   out.loop = r.loops;
   // A matched loop needs no dip at its seam; a one-shot cut out of a phrase needs a soft end.
   out.fadeIn = r.loops ? 0.0f : 3.0f;
   out.fadeOut = r.loops ? 0.0f : 30.0f;
   const int note = (int)std::lround(r.midi);
   static const char* const kNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
   said = std::string("tuned from ") + kNames[((note % 12) + 12) % 12] + std::to_string(note / 12 - 1) + (r.loops ? ", looped" : ", one shot");
   return true;
}

void GenerateSamplesNode::CookIfNeeded(int frameId)
{
   SamplerNode::CookIfNeeded(frameId);
   UserStyle::SettleTaste();
   Poll();
   if (mHasSample && !mJob && GetState() == State::Stale)
      LearningLog::TakeEdited(this);
   // A kept file reloaded from a patch: it is the sample, made from the saved recipe.
   if (!mHasSample && !mJob && !mFilePath.empty())
   {
      mHasSample = true;
      mMade = CurrentRecipe();
   }
   // Reopened from a patch: render the saved recipe again.
   if (mGenerated && !mHasSample && !mJob && !mFailed)
   {
      UserStyle::NoteSaved(part, card, seed);
      mRestoreRange = true;
      mSavedStart = start;
      mSavedEnd = end;
      mSavedPosition = position;
      Generate();
   }
}

void GenerateSamplesNode::Poll()
{
   if (mJob && mJob->done.load(std::memory_order_acquire))
      Finish();
}

void GenerateSamplesNode::VisitParams(ParamVisitor& v)
{
   SamplerNode::VisitParams(v);
   v.Int("seed", seed);
   v.Int("card", card);
   v.Float("variation", variation);
   v.Int("bars", bars);
   v.Bool("followTransport", followTransport);
   v.Bool("followScale", followScale);
   v.Int("part", part);
   v.Float("tone", tone);
   v.Float("energy", energy);
   v.Float("space", space);
   v.Float("mood", mood);
   v.Bool("keepSeed", keepSeed);
   v.Bool("generated", mGenerated);
   v.Int("genVersion", mGenVersion); // not a control: the generator that made the saved sample
   seed = std::clamp(seed, 0, 99999);
   variation = std::clamp(variation, 0.0f, 1.0f);
   bars = SnapBars(bars);
   part = std::clamp(part, 0, (int)SampleStyles::Part::Count - 1);
   tone = std::clamp(tone, -1.0f, 1.0f);
   energy = std::clamp(energy, -1.0f, 1.0f);
   space = std::clamp(space, -1.0f, 1.0f);
   mood = std::clamp(mood, -1.0f, 1.0f);
}
