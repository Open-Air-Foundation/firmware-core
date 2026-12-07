# RGB Bar Service

During Gen 10 bring-up, each dispatched sensor event requests
`LedIndication::WifiConnected`. The resulting solid green bar confirms
sensor-event delivery, including events with invalid measurement fields.
The indication name is reserved for future Wi-Fi integration.
[Orchestrator](../main/ooa_orchestrator.cpp)

`LedService::show()` sends a value notification directly to its worker.
The worker applies the latest pending indication through the board’s
`LedBar` interface. The Gen 10 RMT driver fills all 11 GRB pixels. The
worker sleeps between requests, logs a failed write, and can service the
next indication. If the bar or worker is unavailable, requests have no
effect. [LED service](../main/led/ooa_led_service.cpp) ·
[RMT driver](../main/led/ooa_rmt_led_bar.cpp) ·
[LED service tests](../tests/ooa_led_service.tests.cpp)
