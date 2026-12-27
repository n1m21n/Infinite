#include "DrawNode.h"

#include "gl3.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "GlContext.h"
#include "TileStore.h"
#include "Transport.h"

namespace
{
   const std::vector<std::string> kBrushNames = {
      "Soft Round", "Hard Round", "Square", "Spray", "Chalk", "Ink Bleed"
   };

   const char* kCompositeFrag =
      "#version 150\n"
      "in vec2 vUv;\n"
      "out vec4 fragColor;\n"
      "uniform sampler2D uBase;\n"
      "uniform sampler2D uPaint;\n"
      "uniform int uHasBase;\n"
      "void main() {\n"
      "   vec4 paint = texture(uPaint, vUv);\n"
      "   if (uHasBase == 0) { fragColor = paint; return; }\n"
      "   vec4 base = texture(uBase, vUv);\n"
      "   float outA = paint.a + base.a * (1.0 - paint.a);\n"
      "   vec3 rgb = paint.rgb * paint.a + base.rgb * base.a * (1.0 - paint.a);\n"
      "   fragColor = vec4(rgb / max(outA, 1e-4), outA);\n"
      "}\n";
}

const std::vector<std::string>& DrawNode::BrushNames()
{
   return kBrushNames;
}

DrawNode::~DrawNode()
{
   GLUtil::DestroyFbo(mCanvas);
   GLUtil::DestroyFbo(mComposite);
   if (mCompositeProgram != 0)
      glDeleteProgram(mCompositeProgram);
}

bool DrawNode::EnsureShaders()
{
   if (mShaderTried)
      return mCompositeProgram != 0;
   mShaderTried = true;
   mCompositeProgram = GLUtil::CompileProgram(kCompositeFrag);
   return mCompositeProgram != 0;
}

DrawNode::Stamp DrawNode::MakeStamp(float x, float y, float seed) const
{
   Stamp s;
   s.x = x;
   s.y = y;
   s.seed = seed;
   s.size = brushSize;
   s.opacity = opacity;
   s.hardness = hardness;
   s.brush = brush;
   s.erase = eraser;
   s.color[0] = color[0];
   s.color[1] = color[1];
   s.color[2] = color[2];
   return s;
}

// Delta-encoded: "v1" then a stream of terms. A "B..." term updates the
// running brush state (emitted only when it changes); any other term is a
// stamp inheriting that state. Keeping brush state out of most stamps is
// what keeps a real drawing (tens of thousands of stamps) from producing a
// multi-megabyte patch line - see the comment on VisitParams.
const std::string& DrawNode::RecordingText()
{
   if (mTextStamps > mRecorded.size())
   {
      mRecordingText = "v1";
      mTextStamps = 0;
   }
   std::string& out = mRecordingText;
   Stamp& running = mTextBrush;
   bool haveState = mTextStamps > 0;
   char buf[160];
   for (; mTextStamps < mRecorded.size(); mTextStamps++)
   {
      const RecordedStamp& r = mRecorded[mTextStamps];
      const Stamp& s = r.stamp;
      const bool changed = !haveState ||
         s.brush != running.brush || s.size != running.size || s.opacity != running.opacity ||
         s.hardness != running.hardness || s.erase != running.erase ||
         s.color[0] != running.color[0] || s.color[1] != running.color[1] || s.color[2] != running.color[2];
      if (changed)
      {
         snprintf(buf, sizeof(buf), ";B%d,%.6g,%.6g,%.6g,%d,%.6g,%.6g,%.6g",
                  s.brush, (double)s.size, (double)s.opacity, (double)s.hardness,
                  s.erase ? 1 : 0, (double)s.color[0], (double)s.color[1], (double)s.color[2]);
         out += buf;
         running = s;
         haveState = true;
      }
      snprintf(buf, sizeof(buf), ";%.6g,%.6g,%.6g,%.9g", (double)s.x, (double)s.y, (double)s.seed, r.beat);
      out += buf;
   }
   return out;
}

void DrawNode::SetRecording(std::vector<RecordedStamp> recorded)
{
   mRecorded = std::move(recorded);
   mRecordingText = "v1";
   mTextStamps = 0;
   mRecording = false;
   mPlayIndex = 0;
}

std::vector<DrawNode::RecordedStamp> DrawNode::DecodeRecording(const std::string& str)
{
   std::vector<RecordedStamp> recorded;
   Stamp running;
   bool haveState = false;
   bool first = true;
   size_t start = 0;
   while (start <= str.size())
   {
      const size_t sep = str.find(';', start);
      const std::string term = str.substr(start, sep == std::string::npos ? std::string::npos : sep - start);

      if (first)
      {
         first = false; // version tag, ignored - nothing to parse yet
      }
      else if (!term.empty() && term[0] == 'B')
      {
         const std::string body = term.substr(1);
         std::vector<std::string> parts;
         size_t p = 0;
         while (p <= body.size())
         {
            const size_t c = body.find(',', p);
            parts.push_back(body.substr(p, c == std::string::npos ? std::string::npos : c - p));
            if (c == std::string::npos)
               break;
            p = c + 1;
         }
         if (parts.size() >= 8)
         {
            Stamp s;
            s.brush = atoi(parts[0].c_str());
            s.size = (float)atof(parts[1].c_str());
            s.opacity = (float)atof(parts[2].c_str());
            s.hardness = (float)atof(parts[3].c_str());
            s.erase = atoi(parts[4].c_str()) != 0;
            s.color[0] = (float)atof(parts[5].c_str());
            s.color[1] = (float)atof(parts[6].c_str());
            s.color[2] = (float)atof(parts[7].c_str());
            running = s;
            haveState = true;
         }
         // malformed brush term: skip it, keep the previous running state
      }
      else if (!term.empty() && haveState)
      {
         const size_t c1 = term.find(',');
         const size_t c2 = c1 == std::string::npos ? std::string::npos : term.find(',', c1 + 1);
         const size_t c3 = c2 == std::string::npos ? std::string::npos : term.find(',', c2 + 1);
         if (c1 != std::string::npos && c2 != std::string::npos && c3 != std::string::npos)
         {
            RecordedStamp r;
            r.stamp = running;
            r.stamp.x = (float)atof(term.substr(0, c1).c_str());
            r.stamp.y = (float)atof(term.substr(c1 + 1, c2 - c1 - 1).c_str());
            r.stamp.seed = (float)atof(term.substr(c2 + 1, c3 - c2 - 1).c_str());
            r.beat = atof(term.substr(c3 + 1).c_str());
            recorded.push_back(r);
         }
         // malformed stamp term: skip it
      }

      if (sep == std::string::npos)
         break;
      start = sep + 1;
   }
   return recorded;
}

void DrawNode::StartRecording()
{
   StopPlayback();
   SetRecording({});
   mRecording = true;
   mRecordStartBeat = Transport::Instance().Beats();
}

void DrawNode::StopRecording()
{
   mRecording = false;
}

void DrawNode::PlayRecording()
{
   if (mRecorded.empty())
      return;
   mPlaying = true;
   mRecording = false;
   ClearCanvas(); // replay draws onto a fresh canvas
   RestartReplay();
}

void DrawNode::RestartReplay()
{
   mPlayStartBeat = Transport::Instance().Beats();
   mPlayIndex = 0;
   mPlayhead = 0.0;
}

void DrawNode::StopPlayback()
{
   if (mPlaying)
      mCanvasPainted = true; // what the replay left behind stays on the canvas
   mPlaying = false;
}

void DrawNode::ClearRecording()
{
   StopPlayback();
   SetRecording({});
}

void DrawNode::ClearCanvas()
{
   mNeedsClear = true;
   mCanvasText.clear();
   mCanvasPainted = false;
   mCanvasToUpload = false;
}

const std::string& DrawNode::CanvasText()
{
   if (mPlaying || mCanvas.fbo == 0 || CurrentGlWindow() == nullptr)
      return mCanvasText;
   // Stamps painted since the last frame are part of the picture too. Not while a clear is due: the cook drops them.
   if (!mNeedsClear)
      FlushStamps();
   if (!mCanvasPainted)
      return mCanvasText;
   mCanvasPainted = false;

   constexpr int kT = TileStore::kTile;
   const int w = mCanvas.w, h = mCanvas.h;
   std::vector<uint8_t> all((size_t)w * h * 4), tile;
   GLint was = 0;
   glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &was);
   glBindFramebuffer(GL_READ_FRAMEBUFFER, mCanvas.fbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, all.data());
   glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)was);

   std::string text = std::to_string(w) + "x" + std::to_string(h);
   bool any = false;
   char sep = ' ';
   for (int y0 = 0; y0 < h; y0 += kT)
      for (int x0 = 0; x0 < w; x0 += kT)
      {
         const int tw = std::min(kT, w - x0), th = std::min(kT, h - y0);
         tile.resize((size_t)tw * th * 4);
         for (int y = 0; y < th; y++)
            std::copy_n(&all[((size_t)(y0 + y) * w + x0) * 4], (size_t)tw * 4, &tile[(size_t)y * tw * 4]);
         const std::string key = TileStore::Put(tile.data(), tw, th);
         any = any || key != "-";
         text += sep;
         text += key;
         sep = ',';
      }
   mCanvasText = any ? text : std::string();
   mCanvasToUpload = false;
   return mCanvasText;
}

void DrawNode::SetCanvas(const std::string& text)
{
   ClearCanvas();
   mPending.clear();
   mStrokeActive = false;
   mCanvasText = text;
   mCanvasToUpload = !text.empty();
}

bool DrawNode::CanvasTextFits(int w, int h) const
{
   int tw = 0, th = 0;
   return sscanf(mCanvasText.c_str(), "%dx%d", &tw, &th) == 2 && tw == w && th == h;
}

void DrawNode::UploadCanvas()
{
   constexpr int kT = TileStore::kTile;
   const int w = mCanvas.w, h = mCanvas.h;
   size_t at = mCanvasText.find(' ');
   std::vector<uint8_t> px;
   GLint was = 0;
   glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
   glBindTexture(GL_TEXTURE_2D, mCanvas.tex);
   glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
   for (int y0 = 0; y0 < h && at != std::string::npos; y0 += kT)
      for (int x0 = 0; x0 < w && at != std::string::npos; x0 += kT)
      {
         const size_t next = mCanvasText.find(',', at + 1);
         const std::string key = mCanvasText.substr(at + 1, next == std::string::npos ? next : next - at - 1);
         at = next;
         const int tw = std::min(kT, w - x0), th = std::min(kT, h - y0);
         int gw = 0, gh = 0;
         if (key != "-" && TileStore::Get(key, px, gw, gh) && gw == tw && gh == th)
            glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, tw, th, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
      }
   glBindTexture(GL_TEXTURE_2D, (GLuint)was);
   mCanvasToUpload = false;
   mStrokeCount = 1;
}

void DrawNode::BeginStroke(float x, float y)
{
   mStrokeActive = true;
   mLastX = x;
   mLastY = y;
   mSeedCounter += 3.77f;
   const Stamp s = MakeStamp(x, y, mSeedCounter);
   mPending.push_back(s);
   if (mRecording && mRecorded.size() < kMaxRecordedStamps)
      mRecorded.push_back({ s, Transport::Instance().Beats() - mRecordStartBeat });
   mStrokeCount++;
}

void DrawNode::ContinueStroke(float x, float y)
{
   if (!mStrokeActive)
   {
      BeginStroke(x, y);
      return;
    }

   // Walk along the segment dropping stamps at a fixed spacing, so a fast drag
   // still paints a continuous line rather than dotted islands.
   const float step = std::max(0.002f, brushSize * std::max(0.02f, spacing));
   float dx = x - mLastX;
   float dy = y - mLastY;
   float dist = std::sqrt(dx * dx + dy * dy);
   if (dist < step)
      return;

   const int steps = std::min(256, (int)(dist / step));
   for (int i = 1; i <= steps; i++)
   {
      const float t = (float)i / (float)steps;
      mSeedCounter += 1.31f;
      float jx = 0.0f, jy = 0.0f;
      if (jitter > 0.0f)
      {
         jx = (std::fmod(std::fabs(std::sin(mSeedCounter * 12.9898f) * 43758.5453f), 1.0f) - 0.5f) * jitter * brushSize;
         jy = (std::fmod(std::fabs(std::sin(mSeedCounter * 78.233f) * 43758.5453f), 1.0f) - 0.5f) * jitter * brushSize;
      }
      const Stamp s = MakeStamp(mLastX + dx * t + jx, mLastY + dy * t + jy, mSeedCounter);
      mPending.push_back(s);
      if (mRecording && mRecorded.size() < kMaxRecordedStamps)
         mRecorded.push_back({ s, Transport::Instance().Beats() - mRecordStartBeat });
   }
   mLastX = x;
   mLastY = y;
   mStrokeCount++;
}

void DrawNode::EndStroke()
{
   mStrokeActive = false;
}

BrushEngine::Brush DrawNode::EngineBrush(const Stamp& s) const
{
   // A Draw stamp is one source-over dab, so its opacity is the engine's flow
   // and the stroke ceiling stays at 1. Size is a fraction of the height.
   BrushEngine::Brush b;
   b.tip = std::clamp(s.brush, 0, 5) + BrushEngine::kSoftRound;
   b.size = std::max(1.0f, s.size * (float)mCanvas.h);
   b.hardness = s.hardness;
   b.opacity = 1.0f;
   b.flow = s.opacity;
   b.pressureSize = false;
   b.mode = s.erase ? BrushEngine::kErase : BrushEngine::kNormal;
   b.color[0] = s.color[0];
   b.color[1] = s.color[1];
   b.color[2] = s.color[2];
   return b;
}

void DrawNode::FlushStamps()
{
   if (mPending.empty())
      return;
   if (!mPlaying)
      mCanvasPainted = true;

   // Stamps that share brush settings go down as one engine stroke; a change
   // of brush, colour or eraser starts the next one.
   const float w = (float)mCanvas.w, h = (float)mCanvas.h;
   auto same = [](const Stamp& a, const Stamp& b)
   {
      return a.brush == b.brush && a.size == b.size && a.opacity == b.opacity && a.hardness == b.hardness &&
             a.erase == b.erase && a.color[0] == b.color[0] && a.color[1] == b.color[1] && a.color[2] == b.color[2];
   };
   size_t i = 0;
   while (i < mPending.size())
   {
      const Stamp& first = mPending[i];
      mStroke.Begin(mCanvas, EngineBrush(first), first.x * w, first.y * h, 1.0f);
      size_t j = i + 1;
      while (j < mPending.size() && same(first, mPending[j]))
      {
         mStroke.Dab(mPending[j].x * w, mPending[j].y * h, 1.0f, mPending[j].seed);
         j++;
      }
      int dirty[4];
      mStroke.End(mCanvas, dirty);
      i = j;
   }
   mPending.clear();
}

void DrawNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (!EnsureShaders())
      return;

   unsigned int baseTex = mInput.IsConnected() ? mInput.Pull(frameId) : 0;

   int w, h;
   if (baseTex != 0)
   {
      w = std::max(8, mInput.Width());
      h = std::max(8, mInput.Height());
   }
   else
   {
      w = std::max(8, (int)canvasWidth);
      h = std::max(8, (int)canvasHeight);
   }

   if (mCanvas.w != w || mCanvas.h != h)
   {
      // A new size starts empty. What was painted is kept, and is back when the old size is (an input that comes
      // and goes, an undone size change).
      CanvasText();
      mCanvasToUpload = !mCanvasText.empty();
      mNeedsClear = true;
   }

   if (!GLUtil::EnsureFbo(mCanvas, w, h))
      return;
   GLUtil::EnsureFbo(mComposite, w, h);

   auto clearCanvas = [this]()
   {
      // RunShaderPass clears to transparent before drawing; an empty setup gives
      // a wiped canvas without needing a dedicated clear shader.
      GLUtil::RunShaderPass(mCanvas, mCompositeProgram, [this]()
      {
         glUniform1i(glGetUniformLocation(mCompositeProgram, "uHasBase"), 0);
         glActiveTexture(GL_TEXTURE1);
         glBindTexture(GL_TEXTURE_2D, 0);
         glUniform1i(glGetUniformLocation(mCompositeProgram, "uPaint"), 1);
      });
   };

   if (mNeedsClear)
   {
      clearCanvas();
      mNeedsClear = false;
      mStrokeCount = 0;
      mPending.clear();
   }
   if (mCanvasToUpload && CanvasTextFits(w, h))
      UploadCanvas();

   if (mPlaying && !mRecorded.empty())
   {
      const double length = std::max(1e-4, RecordedLength());
      mPlayhead = (Transport::Instance().Beats() - mPlayStartBeat) * std::max(0.01f, playSpeed);
      if (mPlayhead > length)
      {
         if (loopPlayback)
         {
            mPlayhead = 0.0;
            mPlayStartBeat = Transport::Instance().Beats();
            mPlayIndex = 0;
            // clear immediately: the clear block already ran this frame, so
            // deferring would paint the new loop's first stamps over the old one
            clearCanvas();
            mStrokeCount = 0;
            mPending.clear();
         }
         else
         {
            StopPlayback();
         }
      }
      // emit every stamp whose timestamp the playhead has now passed
      while (mPlayIndex < mRecorded.size() && mRecorded[mPlayIndex].beat <= mPlayhead)
      {
         mPending.push_back(mRecorded[mPlayIndex].stamp);
         mPlayIndex++;
      }
   }

   FlushStamps();

   const unsigned int paintTex = GLUtil::FboTexture(mCanvas);
   GLUtil::RunShaderPass(mComposite, mCompositeProgram, [this, baseTex, paintTex]()
   {
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, baseTex != 0 ? baseTex : paintTex);
      glUniform1i(glGetUniformLocation(mCompositeProgram, "uBase"), 0);
      glActiveTexture(GL_TEXTURE1);
      glBindTexture(GL_TEXTURE_2D, paintTex);
      glUniform1i(glGetUniformLocation(mCompositeProgram, "uPaint"), 1);
      glUniform1i(glGetUniformLocation(mCompositeProgram, "uHasBase"), baseTex != 0 ? 1 : 0);
   });
}
