/**
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#ifndef AG_LOCAL_SERVER_ACTION_HANDLER_H
#define AG_LOCAL_SERVER_ACTION_HANDLER_H

#include "types/local_server_result.h"

// Product-supplied dispatcher for POST /api/v1/actions/<id>.
//
// Actions are fire-and-forget commands. trigger() must not block: it
// dispatches the work (for example queues a CO2 calibration on the product's
// worker) and returns immediately. No progress is reported; a consumer
// observes the effect indirectly (for example the CO2 reading settling after
// calibration).
class ActionHandler {
public:
  virtual ~ActionHandler() = default;

  // Dispatch a named action. The component maps the result to a status:
  // Dispatched -> 200, Rejected -> 403, NotSupported -> 404, Busy -> 503.
  // Rejected is a policy, state, or duplicate-command refusal; Busy indicates
  // temporary admission pressure that a client may retry.
  virtual ActionResult trigger(ActionId action) = 0;
  // A CO2 calibration to the reference concentration target_ppm (POST
  // calibrate-co2 with {"targetPpm": N}); same status mapping.
  virtual ActionResult trigger_co2_calibration(int target_ppm) {
    (void)target_ppm;
    return {ActionStatus::NotSupported};
  }
};

#endif // AG_LOCAL_SERVER_ACTION_HANDLER_H
