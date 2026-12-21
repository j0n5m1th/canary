# The Board is stateless

The firmware stores no settings. Everything it shows or does comes from the Robot program over NetworkTables (the active page, custom pages, the accent color, the render orientation) and is gone when the Board reboots or the connection drops. A new setting is a new NetworkTables topic, never a stored value, and flash-backed settings are not to be proposed. The one exception is the Log store, which holds Saved logs and is written only by `src/log_store/` through its single flash entry point.

The Board has no settings UI and no state to get out of step with the robot's code, so a team changes how it behaves by redeploying robot code, not by touching the Board.

A MicroSD card in the slot takes over all persistent log storage while it is present: logs go in the card's root folder under the same oldest-first rotation, the card is never formatted, and nothing else is written to it. Without a card the flash store behaves as before.
