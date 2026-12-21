# Publish /CameraPublisher/<name>/streams (string[]) to an NT4 server for
# camera-discovery testing -- scripts/nt4-client.py has no string[] type.
# Usage: publish_streams.py <host> <camera> <live|gone> [hold_s] [url]
#   live -> ["mjpg:<url>"]   (default url http://172.27.0.1:1182/)
#   gone -> ["usb:0"]        (a value with no mjpg: entry -- expiry)
import sys
import time
from pathlib import Path

if any(a in ("-h", "--help") for a in sys.argv[1:]):
    print(__doc__ or "Usage: publish_streams.py <host> <camera> <live|gone> [hold_s] [url]")
    sys.exit(0)

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ntcore_import import require_ntcore

ntcore = require_ntcore()

host, camera, mode = sys.argv[1], sys.argv[2], sys.argv[3]
hold = float(sys.argv[4]) if len(sys.argv) > 4 else 5.0
url = sys.argv[5] if len(sys.argv) > 5 else "http://172.27.0.1:1182/"

inst = ntcore.NetworkTableInstance.getDefault()
inst.startClient4("canary-stream-publisher")
inst.setServer(host, 5810)
deadline = time.time() + 10.0
while not inst.isConnected() and time.time() < deadline:
    time.sleep(0.1)
if not inst.isConnected():
    print("ERROR: could not connect to NT4 server", file=sys.stderr)
    sys.exit(1)

topic = inst.getTable("CameraPublisher").getSubTable(camera).getStringArrayTopic("streams")
pub = topic.publish()
value = [f"mjpg:{url}"] if mode == "live" else ["usb:0"]
pub.set(value)
print(f"published /CameraPublisher/{camera}/streams = {value}, holding {hold}s")
time.sleep(hold)
pub.close()
inst.stopClient()
print("publisher closed")
