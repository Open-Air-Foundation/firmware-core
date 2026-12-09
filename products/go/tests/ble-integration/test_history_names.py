"""BLE History route names on a bonded Go device."""

import cbor2
import pytest
import pytest_asyncio

import ago_protocol as proto
from test_history import _list_sessions
from test_status_notify import _ensure_tracking_idle, _read_status, tracking_without_gps_restart
from test_tracking_duration import tracking_command


@pytest.fixture
def history_reply(ago_client, history_notifications, ago_notify_timeout):
    async def send(request):
        await ago_client.write_gatt_char(proto.CHAR_HISTORY_UUID, request, response=True)
        raw = await history_notifications.wait_for(ago_notify_timeout)
        tag, reply = proto.parse_history_notification(raw)
        assert tag == proto.HISTORY_TAG_CBOR, reply
        return reply
    return send


@pytest_asyncio.fixture
async def start_test_route(
    tracking_without_gps_restart, tracking_command, history_reply, ago_client,
    config_notifications, status_notifications, ago_notify_timeout,
):
    await _ensure_tracking_idle(ago_client, config_notifications, status_notifications, ago_notify_timeout)
    created = []

    async def start():
        await tracking_command("start_tracking")
        status = await _read_status(ago_client)
        assert status["trk"] == proto.TRACKING_STATES["recording"] and status["session"] > 0
        created.append(status["session"])
        return status["session"]

    try:
        yield start
    finally:
        await _ensure_tracking_idle(ago_client, config_notifications, status_notifications, ago_notify_timeout)
        for session in created:
            assert await history_reply(proto.encode_history_delete(session)) == {
                "type": "deleted", "session": session,
            }


async def test_name_during_and_after_tracking(
    start_test_route, tracking_command, ago_client, history_notifications, history_reply,
    ago_notify_timeout,
):
    session = await start_test_route()

    async def entry():
        sessions = await _list_sessions(ago_client, history_notifications, ago_notify_timeout)
        return next(item for item in sessions if item["id"] == session)

    async def set_name(name):
        assert await history_reply(proto.encode_history_set_name(session, name)) == {
            "type": "name_set", "session": session,
        }

    assert "name" not in await entry()
    full_name = "🌳" * 8  # Exactly 32 UTF-8 bytes.
    await set_name(full_name)
    assert (await entry())["name"] == full_name

    invalid = {"type": "error", "err": "invalid_name"}
    for name in (full_name + "x", "a\rb", "a\nb", "a\0b"):
        assert await history_reply(proto.encode_history_set_name(session, name)) == invalid
    request = {"op": "set_name", "session": session}
    assert await history_reply(cbor2.dumps(request)) == invalid
    assert await history_reply(cbor2.dumps({**request, "name": b"bytes"})) == invalid
    # Replace the last byte of a one-byte CBOR text value with invalid UTF-8.
    raw = proto.encode_history_set_name(session, "x")
    assert await history_reply(raw[:-1] + b"\xff") == invalid
    assert (await entry())["name"] == full_name

    await tracking_command("pause_tracking")
    await set_name(" paused=walk ")
    assert (await entry())["name"] == " paused=walk "
    await tracking_command("stop_tracking")
    await set_name("Finished")
    assert (await entry())["name"] == "Finished"
    await set_name("")
    assert "name" not in await entry()
    assert await history_reply(proto.encode_history_set_name(999999999, "Absent")) == {
        "type": "error", "err": "session_not_found",
    }


async def test_named_routes_across_pages(
    start_test_route, tracking_command, ago_client, history_notifications, history_reply,
    ago_notify_timeout,
):
    expected = {}
    for i in range(proto.ROUTE_SESSIONS_PER_PAGE + 1):
        session = await start_test_route()
        await tracking_command("stop_tracking")
        name = f"{i:032d}"
        assert await history_reply(proto.encode_history_set_name(session, name)) == {
            "type": "name_set", "session": session,
        }
        expected[session] = name
    sessions = await _list_sessions(ago_client, history_notifications, ago_notify_timeout)
    assert {s["id"]: s["name"] for s in sessions if s["id"] in expected} == expected
