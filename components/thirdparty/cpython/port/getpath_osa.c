#include "Python.h"
#include "pycore_initconfig.h"
#include "pycore_pathconfig.h"

PyStatus
_PyConfig_InitPathConfig(PyConfig *config, int compute_path_config)
{
    (void)compute_path_config;
    if (!config->module_search_paths_set) {
        config->module_search_paths_set = 1;
    }
    return _PyStatus_OK();
}
