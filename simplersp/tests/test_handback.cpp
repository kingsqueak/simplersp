/*
 * The hand-back tool [4.17] on made-up receivers: what it says, and its exit code.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "check.h"

#ifdef _WIN32

int main()
{
    std::printf("not on Windows: it needs fork\n");
    return check_result();
}

#else

#include <sys/wait.h>
#include <unistd.h>

#include "fake_usb.h"
#include "library.h"

extern "C" int handback_main(int argc, char **argv);

using namespace simplersp;

static std::string prefix;

struct Outcome {
    int code;
    std::string said;
};

/* In a process of its own, as the tool ends with exit() */
static Outcome run(const std::map<std::string, FakeReceiver> &receivers, std::vector<std::string> args)
{
    const std::string out = prefix + "out.txt";
    const pid_t child = fork();

    if (child == 0) {
        Settings s;
        FakeUsb *usb;

        s.usb.reset(usb = new FakeUsb);
        usb->set([&](auto &r) { r = receivers; });
        s.lock_prefix = prefix;
        Library::get().configure(std::move(s));
        if (!std::freopen(out.c_str(), "w", stdout)) _exit(99);

        std::vector<char *> argv{const_cast<char *>("simplersp_handback")};

        for (std::string &a : args) argv.push_back(&a[0]);
        argv.push_back(nullptr);
        handback_main(static_cast<int>(argv.size() - 1), argv.data());
        _exit(98); /* it should not come back */
    }

    int status = 0;

    CHECK(waitpid(child, &status, 0) == child);

    std::ifstream f(out);
    std::stringstream said;

    said << f.rdbuf();
    std::remove(out.c_str());
    return {WIFEXITED(status) ? WEXITSTATUS(status) : -1, said.str()};
}

static FakeReceiver one(const char *serial, Usb::State state = Usb::State::free)
{
    FakeReceiver r;

    r.serial = serial;
    r.state = state;
    return r;
}

static bool has(const Outcome &o, const char *text)
{
    const bool yes = o.said.find(text) != std::string::npos;

    if (!yes) std::printf("not said: \"%s\" in:\n%s", text, o.said.c_str());
    return yes;
}

int main()
{
    const char *const folder = std::getenv("TMPDIR");

    prefix = std::string(folder && *folder ? folder : "/tmp") + "/simplersp-handback-" + std::to_string(getpid()) + "-";

    const std::map<std::string, FakeReceiver> two = {{"1:1", one("S-1")}, {"1:2", one("S-2")}};
    const std::map<std::string, FakeReceiver> busy = {{"1:1", one("S-1", Usb::State::busy)}, {"1:2", one("S-2")}};
    const std::map<std::string, FakeReceiver> denied = {{"1:1", one("S-1", Usb::State::denied)}};
    std::map<std::string, FakeReceiver> fails = {{"1:1", one("S-1")}};

    fails["1:1"].on_open = [] { throw std::runtime_error("does not answer"); };

    Outcome o = run(two, {});

    CHECK(o.code == 0 && has(o, "S-1: handed back") && has(o, "S-2: handed back"));
    o = run(two, {"S-2"});
    CHECK(o.code == 0 && has(o, "S-2: handed back") && o.said.find("S-1") == std::string::npos);

    /* T8a: one that was named and not handed back, for any reason, is a failure */
    o = run(busy, {"S-1"});
    CHECK(o.code == 1 && has(o, "S-1: left alone") && has(o, "another program is using"));
    o = run(denied, {"S-1"});
    CHECK(o.code == 1 && has(o, "S-1: left alone"));
    o = run(two, {"S-9"});
    CHECK(o.code == 1 && has(o, "S-9: left alone"));
    o = run(fails, {"S-1"});
    CHECK(o.code == 1 && has(o, "S-1: left alone"));
    o = run(two, {"S-1", "S-9"});
    CHECK(o.code == 1 && has(o, "S-1: handed back") && has(o, "S-9: left alone"));

    /* without names, one in use is only told about, as nothing asked for it */
    o = run(busy, {});
    CHECK(o.code == 0 && has(o, "S-2: handed back") && has(o, "Not listed: another program is using"));
    o = run(fails, {});
    CHECK(o.code == 1 && has(o, "S-1: left alone"));
    o = run({}, {});
    CHECK(o.code == 0 && has(o, "No idle receiver"));
    return check_result();
}

#endif
