// A job thread may still be answering when the engine is shut down: nothing reaches the host's sink after that (it may be gone).
#include "../engine/thalamus/thalamus.h"
#include "../engine/jobs/ajob.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

int main(int, char** argv) {
    std::atomic<bool> gone{false}; std::atomic<int> late{0};
    thal::init(argv[0]);
    thal::setSink([&](const std::string&) { if (gone) late++; }, [] {});
    thal::start();
    al::aj::runner().push([] { std::this_thread::sleep_for(std::chrono::milliseconds(3000)); });   // the job threads are busy for a while
    for (int i = 1; i < al::aj::kAjThreads; i++) al::aj::runner().push([] { std::this_thread::sleep_for(std::chrono::milliseconds(3000)); });
    thal::command("{\"cmd\":\"ajob\",\"req\":7,\"kind\":\"none\"}");
    thal::shutdown();
    gone = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(4000));
    printf("%s nothing is said to the host after shutdown (%d late lines)\n", late ? "FAIL" : "ok  ", late.load());
    return late ? 1 : 0;
}
