# Camera video is MJPEG, decoded on core1 straight to the panel

The Systemcore publishes each camera as a list of stream URLs, typically nine `whep:` (WebRTC) and nine `mjpg:`. The Board keeps only the first `mjpg:` URL of each camera and ignores the rest. Core0 fetches the stream over HTTP into one of two buffers borrowed from LVGL's pool and hands a complete frame to core1, which decodes it with JPEGDEC, scales it to the page and writes each block directly to the panel through the Board interface. There is no frame buffer: the panel keeps the picture in its own memory. When core1 is busy a frame is dropped and the newest wins, and only one stream decodes at a time.

MJPEG because the RP2350 cannot decode H.264. WebRTC is not ruled out in principle, and the project is open to it if it ever becomes possible, but nothing on the chip is expected to make it so.

Core1 is used for nothing else, and nothing it calls may use lwIP, `debug_log_*` or LVGL beyond pure helpers. Its panel writes go through the display driver's cross-core bus lock. A Board without blit support shows a caption that the camera page is not supported and opens no stream.
