#include "freedreno/common/freedreno_devices.h"
const struct fd_dev_info *wrap_fd_dev_info_raw(struct fd_dev_id *id) { return fd_dev_info_raw(id); }
unsigned wrap_fd_dev_gen(struct fd_dev_id *id) { return fd_dev_gen(id); }
