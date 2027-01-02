// macOS: a SysEx that never ends takes no more than 1 MB. The reader is called directly: no MIDI port is opened.
#include <CoreMIDI/CoreMIDI.h>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#define private public   // the reader is a private part of the backend
#include "../app/platform/mac/midi_mac.cpp"
#undef private
// the rest of the app's MIDI, which a lone message to the reader never reaches
void fn::ctl::MidiSystem::deliver(const std::string&, const fn::ctl::MidiIn&, long long) {}
void fn::ctl::UmpReader::read(const uint32_t*, size_t, std::vector<fn::ctl::MidiIn>&) {}

int main() {
    fn::ctl::InState st;
    std::vector<uint8_t> mem(sizeof(MIDIPacketList) + 1024);
    auto* list = (MIDIPacketList*)mem.data();
    list->numPackets = 1; list->packet[0].timeStamp = 0; list->packet[0].length = 256;
    memset(list->packet[0].data, 1, 256); list->packet[0].data[0] = 0xF0;
    fn::ctl::CoreMidi::read(list, nullptr, &st);
    list->packet[0].data[0] = 1;
    for (int i = 0; i < 8192; i++) fn::ctl::CoreMidi::read(list, nullptr, &st);   // 2 MB, no end
    const bool good = st.sx.size() <= (1u << 20) + 1;
    printf("%s a SysEx without an end stops growing (%zu bytes kept)\n", good ? "ok  " : "FAIL", st.sx.size());
    return good ? 0 : 1;
}
