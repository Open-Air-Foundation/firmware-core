"""BLE live refresh on a bonded Go; settings are restored and tracking ends Idle."""

import asyncio
import math

import pytest
import pytest_asyncio

import ago_protocol as proto
from test_measurement_history import _list_logs
from test_status_notify import (
    _ensure_tracking_idle,
    _read_status,
    tracking_without_gps_restart,
)
from test_tracking_duration import _assert_unchanged, _next_tracking_status, tracking_command

IDLE_INTERVAL_SECONDS = 300
PM_HOLD_SECONDS = 30
SETTLE_MARGIN_SECONDS = 5
SCHEDULE_MARGIN_SECONDS = 20
READING_COUNT = 10
READING_PAUSE_SECONDS = 2


async def _next_refresh_reading(collector, timeout):
    payload = proto.decode_cbor(await collector.wait_for(timeout))
    assert isinstance(payload, dict), payload
    assert proto.MEASURES_ALWAYS_PRESENT <= payload.keys() <= proto.MEASURES_ALL_KEYS
    for key, value in payload.items():
        assert type(value) in proto.MEASURES_FIELD_TYPES[key], (key, value)
    assert payload["ts"] >= 0
    # A successful device run must deliver actual PM readings, not just a timestamp.
    for key in ("pm1", "pm25", "pm10"):
        assert key in payload and math.isfinite(payload[key]) and payload[key] >= 0, payload
    return payload


async def _refresh_once(client, config, measures, timeout):
    assert config.drain_pending() == [], "Unexpected Config notification before refresh"
    assert measures.drain_pending() == [], "Unexpected Measures notification before refresh"
    await client.write_gatt_char(
        proto.CHAR_CONFIG_UUID, proto.encode_command("refresh"), response=True,
    )
    result = proto.decode_cbor(await config.wait_for(timeout))
    assert result == {"type": "cmd_result", "cmd": "refresh", "ok": True}, result
    # Measures can already be queued when the Config acknowledgement is consumed.
    return await _next_refresh_reading(measures, timeout)


async def _expect_no_reading(collector, seconds):
    with pytest.raises(asyncio.TimeoutError):
        await collector.wait_for(seconds)


@pytest_asyncio.fixture
async def refresh_settings(
    tracking_without_gps_restart, ago_client, config_notifications,
    status_notifications, ago_notify_timeout,
):
    original = proto.decode_cbor(bytes(await ago_client.read_gatt_char(proto.CHAR_CONFIG_UUID)))

    async def set_value(key, value):
        current = proto.decode_cbor(bytes(await ago_client.read_gatt_char(proto.CHAR_CONFIG_UUID)))
        if current[key] == value:
            return
        await ago_client.write_gatt_char(
            proto.CHAR_CONFIG_UUID, proto.encode_config_set(**{key: value}), response=True,
        )
        result = proto.decode_cbor(await config_notifications.wait_for(ago_notify_timeout))
        assert result == {"type": "config", key: value}, result

    try:
        await _ensure_tracking_idle(
            ago_client, config_notifications, status_notifications, ago_notify_timeout,
        )
        yield set_value
    finally:
        # Stop before restoring intervals so cleanup does not leave a test session active.
        try:
            await _ensure_tracking_idle(
                ago_client, config_notifications, status_notifications, ago_notify_timeout,
            )
        finally:
            for key in ("log_m", "idle_int"):
                config_notifications.drain()
                await set_value(key, original[key])


@pytest_asyncio.fixture
async def idle_refresh(
    refresh_settings, config_notifications, measures_notifications, status_notifications,
):
    # Force a real interval change even when the saved interval is already 300 s.
    # That establishes a fresh scheduled deadline without requesting a reading.
    await refresh_settings("idle_int", 2 * IDLE_INTERVAL_SECONDS)
    before = asyncio.get_running_loop().time()
    await refresh_settings("idle_int", IDLE_INTERVAL_SECONDS)
    # Allow earlier acquisition and PM holds to finish before counting responses.
    await asyncio.sleep(PM_HOLD_SECONDS + SETTLE_MARGIN_SECONDS)
    config_notifications.drain()
    measures_notifications.drain()
    status_notifications.drain()
    return before + IDLE_INTERVAL_SECONDS - SCHEDULE_MARGIN_SECONDS


async def test_repeated_refreshes_are_live_only(
    idle_refresh, refresh_settings, ago_client, config_notifications,
    measures_notifications, history_notifications, ago_notify_timeout,
):
    async with asyncio.timeout_at(idle_refresh):
        await refresh_settings("log_m", True)
        before_logs = await _list_logs(ago_client, history_notifications, ago_notify_timeout)
        before_config = proto.decode_cbor(bytes(await ago_client.read_gatt_char(proto.CHAR_CONFIG_UUID)))
        for count in range(1, READING_COUNT + 1):
            await _refresh_once(
                ago_client, config_notifications, measures_notifications, ago_notify_timeout,
            )
            await _expect_no_reading(measures_notifications, READING_PAUSE_SECONDS)
            assert measures_notifications.count == count, "More than one reading per refresh"
            assert config_notifications.drain_pending() == [], "Unexpected extra Config response"
        await _expect_no_reading(measures_notifications, ago_notify_timeout)
        assert config_notifications.drain_pending() == []
        assert await _list_logs(ago_client, history_notifications, ago_notify_timeout) == before_logs
        assert proto.decode_cbor(bytes(await ago_client.read_gatt_char(proto.CHAR_CONFIG_UUID))) == before_config
        assert (await _read_status(ago_client))["trk"] == proto.TRACKING_STATES["idle"]


async def test_pending_refresh_returns_busy(
    idle_refresh, tracking_command, config_notifications, measures_notifications,
    ago_notify_timeout,
):
    async with asyncio.timeout_at(idle_refresh):
        await tracking_command("refresh")
        assert measures_notifications.count == 0, "Pending-refresh window was not exercised"
        await tracking_command("refresh", error="busy")
        await _next_refresh_reading(measures_notifications, ago_notify_timeout)
        await _expect_no_reading(measures_notifications, ago_notify_timeout)
        assert measures_notifications.count == 1
        assert config_notifications.drain_pending() == []


async def test_refresh_after_awake_window(
    idle_refresh, ago_client, config_notifications, measures_notifications, ago_notify_timeout,
):
    async with asyncio.timeout_at(idle_refresh):
        await _refresh_once(
            ago_client, config_notifications, measures_notifications, ago_notify_timeout,
        )
        # Waiting from completion puts the next request beyond the acceptance-based hold.
        # BLE does not expose PM power state, so this checks recovery, not exact sleep timing.
        await _expect_no_reading(measures_notifications, PM_HOLD_SECONDS + SETTLE_MARGIN_SECONDS)
        await _refresh_once(
            ago_client, config_notifications, measures_notifications, ago_notify_timeout,
        )
        await _expect_no_reading(measures_notifications, READING_PAUSE_SECONDS)
        assert measures_notifications.count == 2
        assert config_notifications.drain_pending() == []


@pytest.mark.parametrize("paused", [False, True], ids=["recording", "paused"])
async def test_refresh_rejected_while_tracking(
    refresh_settings, tracking_command, ago_client, config_notifications,
    status_notifications, ago_notify_timeout, paused,
):
    await tracking_command("start_tracking")
    baseline = await _next_tracking_status(status_notifications, ago_notify_timeout)
    assert baseline["trk"] == proto.TRACKING_STATES["recording"]
    assert baseline["session"] > 0
    if paused:
        await tracking_command("pause_tracking")
        baseline = await _next_tracking_status(status_notifications, ago_notify_timeout)
        assert baseline["trk"] == proto.TRACKING_STATES["paused"]
    config = proto.decode_cbor(bytes(await ago_client.read_gatt_char(proto.CHAR_CONFIG_UUID)))
    await tracking_command("refresh", error="already_tracking")
    await _assert_unchanged(
        ago_client, status_notifications, config_notifications, baseline, config,
    )
