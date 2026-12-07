# airgradient-display

Synchronous monochrome e-paper output for a caller-owned framebuffer.
Use [EpaperPanel](hal/epaper_panel.h) in display services and construct the
[SSD1680 driver](drivers/ssd1680.h) in board code.

## Status

`Experimental`. The SSD1680 driver targets the 122 × 250 panel with 128 RAM
columns. Refresh and sleep behavior require verification on the physical panel.

## Integration

Initialize the SPI bus before constructing the panel. Pass the SPI host and
native GPIO numbers for CS, D/C, RESET and BUSY in `SSD1680::Config`, then
call `init()`. CS, D/C and RESET require output-capable pins. BUSY uses an
input with a pull-up. The SPI bus must outlive the driver, which owns the SPI
device and its DMA transfer scratch space.

The caller owns the renderer, image orientation, pixels and refresh policy.
Serialize calls to each panel instance. A refresh holds the SPI bus through
the update and BUSY wait. Keep the source bytes valid and unmodified until
the call returns.

## Frame Format

Both full-frame methods take exactly `SSD1680::FRAME_BYTES` (4,000 bytes).
Supply 250 rows of 16 bytes each, starting at the top of the image. Within
each byte the leftmost pixel is bit 7. A set bit is white. The last six bits
of each row are off the glass and should be set to white.

| Operation | Pixel Buffer | Result |
|---|---|---|
| `refresh_full()` | Full frame | Runs the full waveform and establishes the previous image. |
| `refresh_fast()` | Full frame | Runs the fast waveform and establishes the previous image. |
| `refresh_partial()` | Packed rectangle | Updates the region and synchronizes both RAM planes. |
| `deep_sleep()` | None | Puts the controller to sleep with the image on the glass. |

Partial coordinates use the same top-left origin as the frame. The region
must fit in the 128 × 250 RAM window, with nonzero width and height and
byte-aligned X and width. Supply exactly `(width / 8) * height` bytes, with
each row directly following the preceding row. For a full-width band, the
caller can pass a pointer into its framebuffer. For a narrower rectangle,
pack its rows at the rectangle's stride.

## Failure and Recovery

All operations return `bool`. Each active-high BUSY wait times out after
10 seconds. An invalid buffer or region fails before any transfer. After
initialization, deep sleep, or an interrupted refresh, send a complete frame
before requesting a partial update. A complete refresh resets the controller
and writes both RAM planes. Following a panel power loss, the caller must
also reestablish the image with a complete refresh.

## Verification

Host-side service tests can supply a fake `EpaperPanel`. On hardware,
check the four corners of a full frame, follow a fast refresh with two
successive partial updates, then sleep and wake with a complete refresh.
Confirm the rest of the image stays stable and that holding BUSY high returns
a failure and releases the SPI bus.
