// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP, worker spectral): the Spectrum view of an audio clip: the clip's part of its recording as a
// spectrogram or a wave, with zoom, selection tools (time, frequency, box, lasso, harmonics, brush), Delete / Extract /
// Attenuate / Erase / Heal / Hear, the list of edits (kept as shapes: click one to move, change or remove it) and the repair panel with the five devices. It talks to the song through SpectralModel (song_model.cpp adapts song::Song).
// Commands: audio.spectral (open for the selected audio clip), audio.spectralDelete / Extract / Heal.
#pragma once
#include <functional>
#include <memory>
#include <string>

#include "core/ui/widgets.h"
#include "frame/commands.h"
#include "frame/json.h"
#include "spectral/edits.h"
#include "spectral/layers.h"
#include "spectral/repair.h"

namespace fn::ui { class ArrangeScreen; }

namespace fn::spectral {

// a clip's sound as the view works with it: what the recording is, and how it lies in the clip
struct ClipSource {
  std::string recording;               // its buffer ("" = the model knows none: no layers)
  std::shared_ptr<const Chans> raw;    // the recording
  double sr = 48000, spb = 24000;      // of the clip's audio (raw has the same rate)
  std::function<Chans(Chans)> laid;    // the recording as the clip plays it (warped); none = as it is. Any thread
  RawMap map;
};

class SpectralModel {
 public:
  virtual ~SpectralModel() = default;
  // the same as clipAudio with the recording behind it, and the sounds of its layers
  virtual bool clipSource(const std::string& id, ClipSource& out);
  virtual LoadFn layerSound(const std::string& id) { (void)id; return [](const std::string&) { return nullptr; }; }
  virtual std::string selectedAudioClip() const = 0;  // "" = no audio clip selected
  virtual std::string clipName(const std::string& id) const { return id; }
  // the clip's whole audio buffer (time 0 = the buffer's start, as the edits' beats), its rate, samples per beat
  virtual bool clipAudio(const std::string& id, Chans& out, double& sr, double& spb) = 0;
  virtual frame::Json sp(const std::string& id) const = 0;  // c.cd.sp ({} when none)
  virtual void setSp(const std::string& id, const frame::Json& sp, const std::string& label) = 0;  // one undo step
  // Extract: the selection as a new buffer, for a new audio track below the clip's track
  virtual void extracted(const std::string& id, const Chans& buf, double sr, int64_t startSample) = 0;
  virtual void heard(bool live) { (void)live; }  // after setSp: the clip sounds different (live = a step of a drag)
  virtual void clipRange(const std::string& id, double& b0, double& b1) const { (void)id; (void)b0; (void)b1; }  // the clip's part of its audio, beats
  virtual std::string barText(const std::string& id, double beat) const { (void)id; (void)beat; return ""; }      // "3.2" = bar 3, beat 2 of the song there
  virtual SkColor color(const std::string& id) const { (void)id; return 0xfff0c060; }                            // the track's
  virtual double gainDb(const std::string& id) const { (void)id; return 0; }
  virtual void preview(const Chans& buf, double sr) = 0;  // Hear the selection
  virtual void previewStop() {}
  virtual void closed() {}  // the view is closed: what was kept for it may go
};

class SpectralEditor;  // the open window (one at a time)

SpectralEditor* openSpectral(ui::Window& w, SpectralModel& m, const std::string& clipId);
SpectralEditor* currentEditor();
// the picture alone, laid over the clip inside `parent` (the Spectral mode of the clip, rest/clip_modes.cpp). over: drawn on top
// of it; onState: another tool; onClose: Escape, or another spectrum opens: the owner hides it, calls editorGone and removes it
SpectralEditor* embedSpectral(ui::View* parent, SpectralModel& m, const std::string& clipId, std::function<void(SkCanvas*)> over, std::function<void()> onState, std::function<void()> onClose);
void editorPlace(SpectralEditor* e, const SkRect& r, double b0, double b1);  // where in `parent`, and which beats of the recording
ui::View* editorView(SpectralEditor* e);
void editorGone(SpectralEditor* e);
std::string editorTool(SpectralEditor* e);
SpectralModel* installedModel();  // the one install() made
// task NGP7 (ni.harmonicRuler): note names (every C, and A) along the frequency axis, on the right
bool& noteRuler();

// editor actions (also what the commands and tests call)
bool editorHasSelection(SpectralEditor* e);
void editorSelect(SpectralEditor* e, const Edit& sel);   // set the selection (tests, the assistant later)
bool editorApply(SpectralEditor* e, const std::string& op);  // "att" (Delete), "erase", "heal": adds an edit
bool editorExtract(SpectralEditor* e);
bool editorHear(SpectralEditor* e);
// the noise print of what is selected in the window open on this clip; false = nothing is selected there (out empty with
// true = the selection is too short to learn from)
bool editorNoisePrint(const std::string& clipId, std::vector<float>& out);
void editorSetTool(SpectralEditor* e, const std::string& tool);  // time | freq | box | lasso | harm | brush
void editorZoom(SpectralEditor* e, double b0, double b1);        // visible beats
double editorLastMs(SpectralEditor* e);                          // the last render (repair + edits + picture), ms
int editorDrawn(SpectralEditor* e);                              // how many pictures were worked out from the sound
void editorQuietest(SpectralEditor* e, double db);               // the quietest level drawn (Axis menu), -60 to -120 dB
double editorHead(SpectralEditor* e);                            // the window's play head, beats
bool editorPlaying(SpectralEditor* e);
ui::View* editorCanvas(SpectralEditor* e);                       // the spectrogram (pointer tests)
void editorFlush(SpectralEditor* e);                             // apply a pending re-render now (tests)
frame::Json editorSp(SpectralEditor* e);
SkPoint editorAt(SpectralEditor* e, double beat, double hz);     // where that is in the window (pointer tests)
void editorSongChanged(SpectralModel* m);                        // the open window reads the clip again (undo)
// "Notes" in the window: opens the clip's Pitch Editor (empty = the button is off)
std::function<void(const std::string& clipId)>& notesHook();
// "Unmix…" in the window: takes the clip apart into layers (ai/screens.cpp; empty = the button is not there)
std::function<void(const std::string& clipId)>& unmixHook();
// "Find Instrument" on a marked area: the sound it is in, the recording or one of its layers, and where in it
struct FindAsk {
  std::string clip, layer, layerName;  // layer: "" = the clip has none
  std::shared_ptr<const Chans> sound;
  double sr = 48000, t0 = 0, t1 = 0, f0 = 20, f1 = 20000;  // seconds of the sound, Hz
};
std::function<void(const FindAsk&)>& findHook();  // empty = no button
bool editorFind(SpectralEditor* e);
// the layer the window's tools work on ("" = the whole clip), and a move of the selection to a layer
void editorSetLayer(SpectralEditor* e, const std::string& key);
bool editorMove(SpectralEditor* e, const std::string& to);

void registerCommands(frame::Registry& r, ui::Window& w, std::function<SpectralModel*()> model);
// App wiring: one call from AppCore (the model over the arrangement's song)
void install(frame::Registry& r, ui::Window& w, ui::ArrangeScreen* arr);

}  // namespace fn::spectral
