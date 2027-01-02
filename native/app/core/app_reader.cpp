// Fortuan Native: what the app tells a screen reader beyond what each view says of itself (core/ui/reader.h,
// docs/native-ui/screen-reader.md): the parts of the window, the song's knobs, and which buttons are on.
#include "core/app_core.h"
#include "core/ui/reader.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"

namespace fn {

void AppCore::wireReader() {
  fReader = std::make_unique<ui::Reader>(fUi);
  ui::Reader& r = *fReader;
  r.usual = [this]() -> ui::View* { return fArr && !fArr->hidden() ? fArr : nullptr; };
  r.groupOf = [this](const ui::View* v) -> std::string {
    if (v == fArr) return "Arrangement";
    if (v == fArrBottom) return "Transport";
    if (v == fDevices) return "Devices";
    if (fArr && v == fArr->mixer()) return "Mixer";
    if (fArr && v == fArr->pianoRoll()) return "Note editor";
    return {};
  };
  r.commandName = [this](const std::string& id) {
    const frame::CommandDef* c = fFrame ? fFrame->cmds.find(id) : nullptr;
    return c ? c->title : std::string();
  };
  r.knob = [this](const std::string& pid, ui::Spoken& s) {
    if (!fCtlModel) return false;
    const ctl::CParam k = fCtlModel->param(pid);
    if (!k.valid()) return false;
    s.name = fCtlModel->paramLabel(pid);
    if (s.name.empty()) s.name = k.name;
    s.value = k.text;
    return true;
  };
  r.stepKnob = [this](const std::string& pid, int dir) {
    if (!fCtlModel) return false;
    const ctl::CParam k = fCtlModel->param(pid);
    if (!k.valid()) return false;
    fCtlModel->gestureBegin(k.id);
    fCtlModel->setParam(k.id, std::clamp(k.norm + dir * 0.02, 0.0, 1.0));
    fCtlModel->gestureEnd(k.id);
    return true;
  };
  r.actionOn = [this](const std::string& a) {  // "track:mute:@<track id>"
    const song::Song* s = fArr ? fArr->song() : nullptr;
    const size_t at = a.find(":@");
    if (!s || at == std::string::npos) return -1;
    const std::string what = a.substr(0, at), id = a.substr(at + 2);
    for (const song::Track& t : s->tracks) {
      if (t.id != id) continue;
      if (what == "track:mute") return (int)t.mute;
      if (what == "track:solo") return (int)t.solo;
      if (what == "track:arm") return (int)fArr->armed(id);
      if (what == "head:read") return (int)t.read;
      if (what == "head:write") return (int)t.autoArm;
    }
    return -1;
  };
}

}  // namespace fn
