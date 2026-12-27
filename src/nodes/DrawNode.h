#pragma once

#include <string>
#include <vector>

#include "INode.h"
#include "ImageCable.h"
#include "GLUtil.h"
#include "BrushEngine.h"
#include "TakeText.h"

// A paintable canvas. Strokes accumulate into a persistent FBO, so painting is
// destructive-to-the-buffer but the node itself stays a normal graph citizen -
// it can be fed by an input (paint over an image) and feeds anything downstream.
//
// Brush tips are generated procedurally rather than shipped as image packs:
// downloadable brush sets are almost always licensed, and a distance-field tip
// scales to any size without resampling artefacts.
class DrawNode : public INode
{
public:
   static INode* Create() { return new DrawNode(); }
   static const std::vector<std::string>& BrushNames();

   ~DrawNode() override;

   unsigned int GetOutputTexture() override { return GLUtil::FboTexture(mComposite); }
   int GetOutputWidth() const override { return mComposite.w; }
   int GetOutputHeight() const override { return mComposite.h; }
   void CookIfNeeded(int frameId) override;

   ImageCable& Input() { return mInput; }
   INode* BypassSource() override { return mInput.GetSource(); }

   // Called by the editor while the user drags on the node's preview. Coordinates
   // are normalised 0..1 with the origin bottom-left, matching texture space.
   void BeginStroke(float x, float y);
   void ContinueStroke(float x, float y);
   void EndStroke();
   void ClearCanvas();

   bool HasStrokes() const { return mStrokeCount > 0 || mCanvasPainted || !mCanvasText.empty(); }

   // --- stroke recording -------------------------------------------------
   // Every stamp is logged with the brush settings in force at the time and a
   // transport timestamp, so replay reproduces the drawing exactly, including
   // colour and brush changes mid-drawing.
   void StartRecording();
   void StopRecording();
   void PlayRecording();
   void StopPlayback();
   void ClearRecording();
   bool IsRecordingStrokes() const { return mRecording; }
   bool IsPlayingBack() const { return mPlaying; }
   size_t RecordedStamps() const { return mRecorded.size(); }
   double RecordedLength() const { return mRecorded.empty() ? 0.0 : mRecorded.back().beat; }
   double PlayheadBeats() const { return mPlayhead; }
   bool RecordingCapped() const { return mRecorded.size() >= kMaxRecordedStamps; }

   bool loopPlayback = true;
   float playSpeed = 1.0f;

   int brush = 0;
   float brushSize = 0.05f;
   float opacity = 0.8f;
   float hardness = 0.5f;
   float spacing = 0.25f;   // as a fraction of the brush size
   float jitter = 0.0f;
   bool eraser = false;
   float color[3] = { 1.0f, 1.0f, 1.0f };
   float canvasWidth = 1024.0f;
   float canvasHeight = 1024.0f;

   // The painted canvas is saved as the keys of its tiles (core/TileStore.h),
   // the way the 2D View keeps a paint layer: the text stays short, a patch
   // file carries the pixels once as `blob` lines, and an undo step that did
   // not touch the canvas costs nothing. The stroke recording is a list of
   // small structs, encoded into a Text param. Brush state is delta-encoded -
   // emitted only when it changes from the previous stamp - because a real
   // drawing can produce tens of thousands of stamps.
   void VisitParams(ParamVisitor& v) override
   {
      v.Bool("loopPlayback", loopPlayback); v.Float("playSpeed", playSpeed);
      v.Int("brush", brush); v.Float("brushSize", brushSize);
      v.Float("opacity", opacity); v.Float("hardness", hardness);
      v.Float("spacing", spacing); v.Float("jitter", jitter);
      v.Bool("eraser", eraser); v.Color("color", color);
      v.Float("canvasWidth", canvasWidth); v.Float("canvasHeight", canvasHeight);
      const bool wasPlaying = mPlaying;
      v.Bool("replay", mPlaying);
      std::string encoded = RecordingText();
      v.Text("recording", encoded);
      if (encoded != mRecordingText && !TakeText::RunningTakeHolds(mRecording, mRecordingText, encoded))
         SetRecording(DecodeRecording(encoded));
      mPlaying = mPlaying && !mRecording && !mRecorded.empty();
      std::string canvas = CanvasText();
      v.Text("canvas", canvas);
      if (canvas != mCanvasText)
         SetCanvas(canvas);
      if (mPlaying && !wasPlaying)
         RestartReplay();
   }
   bool LoadsTextInPlace() const override { return true; }

private:
   struct Stamp
   {
      float x = 0.0f;
      float y = 0.0f;
      float seed = 0.0f;
      // Snapshot of the brush at stamp time. Replay must not use the *current*
      // brush, or changing a slider would rewrite history.
      float size = 0.05f;
      float opacity = 0.8f;
      float hardness = 0.5f;
      int brush = 0;
      bool erase = false;
      float color[3] = { 1.0f, 1.0f, 1.0f };
   };

   struct RecordedStamp
   {
      Stamp stamp;
      double beat = 0.0;
   };

   Stamp MakeStamp(float x, float y, float seed) const;

   bool EnsureShaders();
   BrushEngine::Brush EngineBrush(const Stamp& s) const;
   void FlushStamps();

   // mRecorded as text; only the stamps added since the last call are encoded.
   const std::string& RecordingText();
   static std::vector<RecordedStamp> DecodeRecording(const std::string& s);
   void SetRecording(std::vector<RecordedStamp> recorded);
   void RestartReplay();

   // The canvas as "<w>x<h> <key>,<key>,...", empty when nothing is painted. Reads the pixels back only after a
   // hand painted on them. A replay repaints the canvas every lap, so its frames are not saved, only the strokes.
   const std::string& CanvasText();
   void SetCanvas(const std::string& text);
   bool CanvasTextFits(int w, int h) const;
   void UploadCanvas();

   static constexpr size_t kMaxRecordedStamps = 200000;

   ImageCable mInput;
   GLUtil::Fbo mCanvas;     // the painted layer alone
   GLUtil::Fbo mComposite;  // input with the painted layer over it
   BrushEngine::Stroke mStroke;   // the shared brush, one micro-stroke per run of like stamps
   unsigned int mCompositeProgram = 0;
   bool mShaderTried = false;
   bool mNeedsClear = true;
   int mLastCookFrame = -1;

   std::vector<Stamp> mPending;
   bool mStrokeActive = false;
   float mLastX = 0.0f;
   float mLastY = 0.0f;
   int mStrokeCount = 0;
   float mSeedCounter = 0.0f;

   std::string mCanvasText;       // what the canvas held when last read back or loaded
   bool mCanvasPainted = false;   // painted since then
   bool mCanvasToUpload = false;  // mCanvasText waits for a canvas of its size

   std::vector<RecordedStamp> mRecorded;
   std::string mRecordingText = "v1";
   size_t mTextStamps = 0;        // stamps of mRecorded in mRecordingText
   Stamp mTextBrush;              // the brush state at its end
   bool mRecording = false;
   bool mPlaying = false;
   double mRecordStartBeat = 0.0;
   double mPlayStartBeat = 0.0;
   double mPlayhead = 0.0;
   size_t mPlayIndex = 0;
};
