// Fortuan Native: the video of the Visuals (docs/native-ui/visuals.md). A Set says which clip plays when; the Reel holds the
// open clips and hands out the frames of this moment. The main video is tied to the song's beat, so it follows the tempo; a
// hit clip starts on its hit. It knows no window and no app: video/film.h decodes on its own threads.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include "../../model/store.h"  // by its place, as song/song.h does
#include "video/film.h"

namespace fn::visuals {

// the sounds a clip can be given to; "note" = anything an instrument plays
inline constexpr const char* kSounds[] = {"kick", "snare", "clap", "hat", "cymbal", "tom", "perc", "note"};
std::string soundKey(int pitch, bool drum);
std::string roleOf(const std::string& path);  // from the file's name: a sound of kSounds, "idle", or "" (main video)
double bpmOf(const std::string& path);        // "..._124bpm.mp4" -> 124, 0 = the name says none
// how many beats one round of a clip takes: from its tempo when the name says it, else the nearest of 1, 2, 4 ... 64 beats
double clipBeats(double seconds, double bpm);

enum class Style { Cut, Blend, Inset };
// what a sound does to the screen. Pulse is the one all sounds share (Ilja's pick); the others are chosen per sound
enum class Effect { Pulse, Flash, Glow, Sparks, Dots, None };
// where the light takes its colour from
enum class Light { Own, Track, Video };

struct Set {
  std::vector<std::string> clips;
  std::map<std::string, std::string> hits;   // sound -> clip, "-" = none; not there = by name
  std::map<std::string, std::string> parts;  // part name -> clip; not there = by name, else in turn
  std::string idle;                          // while the song is stopped; "" = by name, else the video goes on
  Style style = Style::Cut;
  double intensity = .8;  // 0..1
  int colour = 0;         // tints(), 0 = as filmed
  bool lights = false;    // the light and sparks of the played sounds over the video
  bool hitsOn = true;
  std::string title;      // "" = no text
  bool titleAtStart = false;  // the text goes after the first 4 bars
  bool partNames = false;     // a part's name shows while it plays
  std::map<std::string, std::string> texts;  // part name -> words of its own
  std::map<std::string, Effect> effects;     // sound -> effect; not there = the shared pulse
  Light light = Light::Own;

  bool has(const std::string& clip) const;
  void add(const std::string& clip);
  void remove(const std::string& clip);
  std::string hitClip(const std::string& sound) const;              // "" = none
  std::string mainClip(const std::string& part, int scene) const;   // "" = none
  std::string idleClip() const;                                     // "" = none
  fm::Value value() const;
  static Set from(const fm::Value& v);
};

struct Moment;

// what the Show draws this time
struct Layers {
  sk_sp<SkImage> main, hit;
  Style style = Style::Cut;
  float intensity = 1;
  int colour = 0;
  bool lights = true;
  Light light = Light::Own;
  const std::map<std::string, Effect>* effects = nullptr;  // the set's
};

class Reel {
 public:
  static constexpr double kCutGap = .34;  // two hit clips never start closer (under 3 changes of the screen a second)
  Set set;
  int variation = 0;  // a knob action: the next main clip

  void hit(const std::string& sound, double at);
  // w, h: pixels of the screen. calm: the computer asks for dimmed flashing lights (hit clips are blended, not cut to)
  Layers frames(const Moment& m, int w, int h, bool calm);
  bool hasVideo() const { return !set.clips.empty(); }
  const std::string& hitPlaying() const { return fHit; }
  const std::string& mainPlaying() const { return fMain; }
  double mainAt() const { return fMainAt; }  // seconds into the main clip
  bool ready(const std::string& clip) const;

 private:
  video::Film* film(const std::string& path);
  std::map<std::string, std::unique_ptr<video::Film>> fFilms;
  std::string fMain, fHit;
  sk_sp<SkImage> fMainImg, fHitImg;
  double fHitStart = -1e9, fMainAt = 0, fBeat = 0, fLast = -1;
  int fHitRank = 0;
};

}  // namespace fn::visuals
