# One cooperative main loop on core0, no RTOS

The firmware has no operating system. One loop on core0 services USB, lwIP, the NetworkTables and Systemcore clients, the page manager and LVGL in turn, and core1 is used only for the camera decoder. Nothing preempts the loop, so any code that blocks for long freezes the screen, the USB link and the NetworkTables connection together.

This was not weighed against an alternative. The project started on the Pico SDK with TinyUSB and lwIP in their polling configuration, and the loop is what that gives; an RTOS such as FreeRTOS was never considered. It is recorded because much of the design assumes it: widget `poll()` runs about 30,000 times a second and is gated on a generation counter, callbacks must be cheap and never block, no I2C call may be blocking (use the timeout variants), blocking debug logging is limited to rare events, and the loop's iteration rate is itself a number the project measures.

Status: accepted by default. Revisit if a feature needs genuinely concurrent work that core1 cannot take. That would be a deliberate change to the foundation, not a local one.
