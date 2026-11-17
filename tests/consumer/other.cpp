#include <gyldan/memory/services.h>

gyldan::memory::ProcessToken other_process() {
    return gyldan::memory::SystemProcessProbe{}.current();
}
