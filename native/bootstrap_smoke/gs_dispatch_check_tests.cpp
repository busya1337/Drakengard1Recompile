#include "gs_dispatch_check_policy.h"
#include <cstdlib>

namespace {
void check(bool value) { if (!value) std::abort(); }
}

int main() {
    using namespace drakengard::gpu_detail;
    check(dispatchCheckSetting(nullptr, 3, 1, 64) == 3);
    check(dispatchCheckSetting("", 3, 1, 64) == 3);
    check(dispatchCheckSetting("0", 3, 1, 64) == 3);
    check(dispatchCheckSetting("64", 3, 1, 64) == 64);
    check(dispatchCheckSetting("65", 3, 1, 64) == 3);
    check(dispatchCheckSetting("999999999999999999999999", 3, 1, 64) == 3);
    check(dispatchCheckSetting("-1", 3, 1, 64) == 3);
    check(dispatchCheckSetting("2x", 3, 1, 64) == 3);
    check(dispatchCheckSetting("0", 3, 0, 1000000) == 0);

    DispatchCheckPolicy p;
    p.limit=3; p.skip=2; p.interval=3;
    check(!p.select()); check(!p.select()); check(p.select());
    check(p.record(false,true,100) == DispatchCheckPolicy::Result::Nondeterministic);
    check(p.matches==0 && p.changedBytes==0);
    check(!p.select()); check(!p.select()); check(p.select());
    check(p.record(true,true,0) == DispatchCheckPolicy::Result::NoChange);
    check(!p.select()); check(!p.select()); check(p.select());
    check(p.record(true,true,42) == DispatchCheckPolicy::Result::Match);
    check(p.done() && !p.select());
    check(p.matches==1 && p.noChange==1 && p.nondeterministic==1 && p.changedBytes==42);

    DispatchCheckPolicy bad;
    bad.limit=5;
    check(bad.select());
    check(bad.record(true,false,0) == DispatchCheckPolicy::Result::Mismatch);
    check(bad.done() && !bad.select() && bad.mismatches==1 && bad.matches==0);
}
