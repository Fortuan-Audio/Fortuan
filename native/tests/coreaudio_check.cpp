// macOS: a device that fails to start leaves no listener behind. The system calls are stood in for here: no device is touched.
#include <CoreAudio/CoreAudio.h>
#include <cstdio>
#include <string>

static int listeners = 0;
extern "C" {
OSStatus AudioDeviceCreateIOProcID(AudioObjectID, AudioDeviceIOProc, void*, AudioDeviceIOProcID* id) { *id = (AudioDeviceIOProcID)1; return noErr; }
OSStatus AudioDeviceDestroyIOProcID(AudioObjectID, AudioDeviceIOProcID) { return noErr; }
OSStatus AudioDeviceStart(AudioObjectID, AudioDeviceIOProcID) { return kAudioHardwareUnspecifiedError; }
OSStatus AudioObjectAddPropertyListener(AudioObjectID, const AudioObjectPropertyAddress*, AudioObjectPropertyListenerProc, void*) { listeners++; return noErr; }
OSStatus AudioObjectRemovePropertyListener(AudioObjectID, const AudioObjectPropertyAddress*, AudioObjectPropertyListenerProc, void*) { listeners--; return noErr; }
}

#include "../common/coreaudio.cpp"

int main() {
    al::OutputStream s; std::string err;
    const bool started = s.start(0, al::RenderFn{}, nullptr, err);
    const bool good = !started && listeners == 0;
    printf("%s a failed start leaves no listener (%d left; %s)\n", good ? "ok  " : "FAIL", listeners, err.c_str());
    return good ? 0 : 1;
}
