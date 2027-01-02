// Automation replaced while the project is not playing: the playback thread's pointer moves with it (run under AddressSanitizer).
// The engine's own file is compiled in here, so the test can stand where the command thread stands. No device is opened.
#include "../engine/thalamus/engine.cpp"

int main() {
    BusGraph* g = reinterpret_cast<BusGraph*>(16);   // only its address is compared
    auto* first = new Eng::AutoSet(); first->g = g;
    E.source = 0;
    E.autoCur = first; E.mgLast = first; E.autoW.store(first);   // as a loaded project leaves them
    auto* next = new Eng::AutoSet(); next->g = g;
    mgInstall(next, 0);                                           // a lane edited while stopped
    Eng::AutoSet* S = E.autoW.load();                             // what the playback thread reads next
    const bool good = S->g == g && S == next;                  // reads freed memory when the pointer was left behind
    printf("%s the playback thread is handed the new automation\n", good ? "ok  " : "FAIL");
    E.autoW.store(nullptr); E.mgLast = nullptr; delete E.autoCur; E.autoCur = nullptr;
    return good ? 0 : 1;
}
