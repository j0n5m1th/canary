// The widget palette: what each of the firmware's custom-page kinds is called, how big it starts, and the
// values a freshly dropped one gets. Which MEMBERS a kind takes is not listed here -- the firmware parser
// is asked (engine.ts, KindInfo.use) -- so this file cannot drift from the firmware's rules.
//
// Two groups. The generic kinds read a NetworkTables topic the page names, and start with it EMPTY (the
// user has to say which topic: there is no sensible default, and a stale guess would be published by
// accident). The presets read a value the board gets itself (the Systemcore's battery and addresses, the
// radio, the driver station, ...): they take no topic at all, in the form or in the JSON.
import type { NewWidget } from "./model.ts";

export interface PaletteEntry {
  kind: string;
  title: string;
  hint: string;
  /** Starting span in grid cells. */
  cols: number;
  rows: number;
  decimals: number;
  min: number;
  max: number;
  /** What a freshly dropped widget reads: "" for the generic kinds (the user fills it in), unused for presets. */
  topic: string;
  /** A topic shown as the field's placeholder, to show the shape of one. */
  example?: string;
  /** The label a freshly dropped widget gets. The title for a generic kind; a preset's is the firmware's default. */
  label?: string;
  /** The board knows where the value comes from, so there is no topic to enter. */
  preset?: boolean;
}

const generic = (e: Omit<PaletteEntry, "decimals" | "min" | "max" | "topic"> & Partial<Pick<PaletteEntry, "decimals" | "min" | "max">>): PaletteEntry =>
  ({ decimals: 0, min: 0, max: 100, topic: "", ...e });

const preset = (kind: string, title: string, label: string, hint: string, cols = 4, rows = 1): PaletteEntry =>
  ({ kind, title, label, hint, cols, rows, decimals: 0, min: 0, max: 100, topic: "", preset: true });

// Order is the palette's order. `hint` says what it shows, in the vocabulary of the board.
export const PALETTE: readonly PaletteEntry[] = [
  generic({ kind: "numeric", title: "Number", hint: "A number with a label and optional unit", cols: 2, rows: 1, decimals: 1, example: "/Telemetry/Value" }),
  generic({ kind: "string", title: "Text", hint: "A text value", cols: 4, rows: 1, example: "/Telemetry/Text" }),
  generic({ kind: "boolean", title: "Boolean", hint: "A lit or unlit box", cols: 2, rows: 1, example: "/Telemetry/Flag" }),
  generic({ kind: "number_bar", title: "Bar", hint: "A number as a bar between a minimum and maximum", cols: 4, rows: 1, example: "/Telemetry/Level" }),
  generic({ kind: "radial_gauge", title: "Gauge", hint: "A number as a dial between a minimum and maximum", cols: 2, rows: 2, example: "/Telemetry/Speed" }),
  generic({ kind: "voltage_view", title: "Voltage", hint: "Any voltage, colored by level (the Systemcore's own battery is the Battery widget)", cols: 2, rows: 1, example: "/Robot/Voltage" }),
  generic({ kind: "pose2d", title: "Pose", hint: "A Pose2d: x, y and heading. Heading is the robot's orientation (the way it is facing), not its direction of travel", cols: 4, rows: 1, example: "/Telemetry/Pose" }),
  generic({ kind: "color_view", title: "Color", hint: "A swatch of a color the robot publishes", cols: 1, rows: 1, example: "/Telemetry/Color" }),
  generic({ kind: "match_time", title: "Match time", hint: "A countdown of seconds", cols: 2, rows: 1, example: "/Telemetry/MatchTime" }),
  generic({ kind: "toggle_switch", title: "Switch", hint: "A switch the driver can flip (writes a boolean)", cols: 2, rows: 1, example: "/Tunables/Enabled" }),
  generic({ kind: "number_slider", title: "Slider", hint: "A slider the driver can move (writes a number)", cols: 4, rows: 1, example: "/Tunables/Setpoint" }),
  generic({ kind: "command_button", title: "Command button", hint: "Runs a command you publish to NetworkTables. No trigger to write", cols: 2, rows: 1, example: "/Tunables/Home" }),
  generic({ kind: "selectable", title: "Selectable", hint: "A drop-down list the driver picks from", cols: 4, rows: 1, example: "/Tunables/Auto Selectable" }),
  generic({ kind: "button_group", title: "Button group", hint: "A Selectable as a row of buttons (1 to 4 rows tall)", cols: 4, rows: 1, example: "/Tunables/Mode Selectable" }),
  preset("can_status", "CAN status", "CAN status", "The Systemcore's CAN bus health; reads no topic"),
  preset("canivore", "CANivore", "CANivore", "One CANivore's bus utilization and health; the label is its CANbus name, and it reads no topic", 2, 1),
  preset("battery", "Battery", "Battery", "The Systemcore's battery voltage, colored by level"),
  preset("eth0_ip", "eth0 IP", "eth0 IP", "The Systemcore's wired (eth0) IP address"),
  preset("wifi_ip", "WiFi IP", "WiFi IP", "The Systemcore's WiFi IP address"),
  preset("team_number", "Team number", "Team", "The team number the Systemcore reports", 3),
  preset("radio_ssid", "Radio SSID", "Radio SSID", "The robot radio's WiFi network name"),
  preset("code_running", "Code running", "Code Running", "Lit while robot code is running on the Systemcore"),
  preset("ds_connected", "DS connected", "DS Connected", "Lit while a Driver Station is connected"),
  preset("fms_connected", "FMS connected", "FMS Connected", "Lit while the FMS is connected"),
  preset("alert_count", "Alert count", "Alert Count", "How many alerts are active; a tap opens the Alerts page"),
  preset("usb_ok", "USB", "USB", "Lit while the Systemcore reports no USB fault"),
  preset("rsl_ok", "RSL", "RSL", "Lit while the Systemcore reports no Robot Signal Light fault"),
  preset("io_ok", "IO", "IO", "Lit while the Systemcore reports no SmartIO fault"),
  preset("i2c_ok", "I2C", "I2C", "Lit while the Systemcore reports no I2C (display / IMU) fault"),
  preset("display_ok", "Display", "Display", "Lit while the Systemcore reports no display fault"),
  preset("imu_ok", "IMU", "IMU", "Lit while the Systemcore reports no IMU fault"),
  preset("io_status", "IO channels", "IO", "SmartIO: fault state and what each of the six pins is doing", 4),
  preset("usb_status", "USB ports", "USB", "USB: fault state and which hub ports have a device", 4),
  preset("i2c_status", "I2C buses", "I2C", "The two I2C ports and whether a device answers on each (no fault word)", 4),
  preset("brownout_ok", "Brownout", "Brownout", "Lit while the Systemcore reports no brownout", 2),
  preset("io_link_ok", "IO link", "IO Link", "Lit while the link to the Systemcore's RT subsystem runs at its normal rate", 2),
  preset("code_ready", "Code ready", "Code Ready", "Lit once the robot program has finished starting", 2),
  preset("watchdog_active", "Watchdog", "Watchdog", "Lit while the robot-code watchdog is active", 2),
  preset("rail_3v3", "3.3V rail", "3.3V Rail", "The current on the Systemcore's 3.3 V rail, in amps"),
  preset("io_rate", "IO rate", "IO Rate", "The IO link's update rates, sent / received, in Hz"),
  preset("console_line", "Console line", "Console", "The robot program's latest console line"),
  preset("console_error", "Console error", "Error", "The latest error or warning the robot reported"),
  preset("crash_info", "Crash", "Crash", "The robot program's last crash, if any"),
  preset("fault_counts", "Fault counts", "Faults", "The Systemcore's fault counters: red while active, amber when left over", 3, 2),
  preset("imu_attitude", "IMU attitude", "IMU", "The Systemcore's pitch, roll and yaw in degrees", 2, 2),
  preset("imu_motion", "IMU motion", "IMU Motion", "The Systemcore's acceleration (g) and rotation rate (deg/s)", 3, 2),
  preset("net_wlan0", "WiFi traffic", "WiFi", "wlan0 receive and transmit rate and total", 2, 2),
  preset("net_eth0", "Ethernet traffic", "Ethernet", "eth0 receive and transmit rate and total", 2, 2),
  preset("can_fps", "CAN frame rates", "CAN fps", "Frames per second on each Systemcore CAN bus", 2, 2),
  preset("robot_info", "Robot info", "Robot", "Robot program state: code, watchdog, language, framework, WPILib version", 3, 2),
  preset("mc_banks", "Motor controller banks", "MC Banks", "Current and temperature of the five motor-controller banks", 3, 2),
];

/** Palette groups, in order: the heading each starts with (null for the first, which needs none). */
export const GROUPS: ReadonlyArray<{ title: string | null; hint?: string; has: (e: PaletteEntry) => boolean }> = [
  { title: null, has: (e) => !e.preset },
  { title: "Board data", hint: "Values the board reads itself, so there is no topic to enter.", has: (e) => e.preset === true },
];

export const paletteEntry = (kind: string): PaletteEntry | undefined => PALETTE.find((p) => p.kind === kind);

/** The widget a freshly dropped palette entry becomes. */
export function newWidget(entry: PaletteEntry): NewWidget {
  return {
    kind: entry.kind, topic: entry.topic, label: entry.label ?? entry.title, unit: "", decimals: entry.decimals,
    min: entry.min, max: entry.max, invert: false, cols: entry.cols, rows: entry.rows,
  };
}
