#include "pmcs_nvidia.h"
#include <cassert>
#include <cstring>
int main() {
    assert(pmcs::is_nvidia(0x10de, L"Other"));
    assert(pmcs::is_nvidia(0, L"Mobile NVIDIA"));
    assert(!pmcs::is_nvidia(0x1002, L"AMD"));
    _putenv_s("PMCS_VK_RECORD_WORKER", "");
    _putenv_s("PMCS_VK_ASYNC_SHADERS", "1");
    _putenv_s("VK_LOADER_LAYERS_DISABLE", "");
    pmcs::configure_nvidia(false);
    assert(!getenv("PMCS_VK_RECORD_WORKER"));
    pmcs::configure_nvidia(true);
    assert(!strcmp(getenv("PMCS_VK_RECORD_WORKER"),"0"));
    assert(!strcmp(getenv("PMCS_VK_ASYNC_SHADERS"),"1"));
    assert(!strcmp(getenv("PMCS_VK_NO_VERTEX_REUSE"),"1"));
    assert(!strcmp(getenv("VK_LOADER_LAYERS_DISABLE"),"implicit"));
    _putenv_s("VK_LOADER_LAYERS_DISABLE", "custom");
    pmcs::configure_nvidia(true);
    assert(!strcmp(getenv("VK_LOADER_LAYERS_DISABLE"),"custom"));
}
