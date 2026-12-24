#include "../runner/reference_trace.h"

void tracePeerRead() {
    drakengard::trace::noteEeRead(0x16ffc, 4, 0x77770000);
}
