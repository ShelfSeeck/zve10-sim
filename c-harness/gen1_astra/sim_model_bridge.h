/* Unified Gen1 Astra ModelManager, DataService, and Playback bridge umbrella header.
 * Strictly generic Sony firmware/hardware interfaces only.
 */
#ifndef SIM_MODEL_BRIDGE_H
#define SIM_MODEL_BRIDGE_H

#include "sim_model_core.h"

#ifndef SIM_MODEL_BRIDGE_HOST_TEST
#include "sim_model_runtime.h"
#include "sim_model_shoot.h"
#include "sim_model_playback.h"
#include "sim_model_setup_net.h"
#include "sim_model_dispatch.h"
#endif /* !SIM_MODEL_BRIDGE_HOST_TEST */

#endif /* SIM_MODEL_BRIDGE_H */
