// Robot code that publishes the project's pages. The pages are kept as files in the robot project's
// deploy directory (src/main/deploy/pages/<key>.json) and published once at start, with the publishers
// kept in fields so they are not garbage-collected (docs/nt4-api.md, "Robot-code recipes").
// /Canary/Pages/ reaches every Canary.

export type Language = "java" | "cpp" | "python";

export const LANGUAGES: ReadonlyArray<{ id: Language; label: string }> = [
  { id: "java", label: "Java" },
  { id: "cpp", label: "C++" },
  { id: "python", label: "Python" },
];

const lit = (s: string): string => JSON.stringify(s); // keys cannot hold a quote, backslash or control character

export function robotSnippet(lang: Language, keys: readonly string[]): string {
  const list = keys.map(lit).join(", ");
  const files = keys.map((k) => `${k}.json`).join(", ");
  const folder = "src/main/deploy/pages";
  switch (lang) {
    case "java":
      return `// Save each page's JSON as ${folder}/<key>.json in your robot project
// (${files}), then add this to your Robot class (WPILib 2027) and call
// publishCanaryPages() from its constructor.
import java.io.IOException;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import org.wpilib.driverstation.DriverStationErrors;
import org.wpilib.networktables.NetworkTableInstance;
import org.wpilib.networktables.StringPublisher;
import org.wpilib.system.Filesystem;

  // Keep the publishers in a field: a publisher that is garbage-collected stops publishing.
  private final List<StringPublisher> pagePublishers = new ArrayList<>();

  private void publishCanaryPages() {
    NetworkTableInstance nt = NetworkTableInstance.getDefault();
    for (String key : new String[] {${list}}) {
      StringPublisher publisher = nt.getStringTopic("/Canary/Pages/" + key).publish();
      pagePublishers.add(publisher);
      try {
        publisher.set(Files.readString(
            Filesystem.getDeployDirectory().toPath().resolve("pages/" + key + ".json")));
      } catch (IOException e) {
        DriverStationErrors.reportWarning("Page " + key + " not published: " + e, false);
      }
    }
  }
`;
    case "cpp":
      return `// Save each page's JSON as ${folder}/<key>.json in your robot project
// (${files}), then add this to your Robot class (WPILib 2027) and call
// PublishCanaryPages() from its constructor.
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "wpi/nt/NetworkTableInstance.hpp"
#include "wpi/nt/StringTopic.hpp"
#include "wpi/system/Errors.hpp"
#include "wpi/system/Filesystem.hpp"

 private:
  void PublishCanaryPages() {
    auto nt = wpi::nt::NetworkTableInstance::GetDefault();
    for (const std::string& key : std::vector<std::string>{${list}}) {
      std::ifstream file(wpi::filesystem::GetDeployDirectory() + "/pages/" + key + ".json");
      if (!file) {
        WPILIB_ReportWarning("Page {} not published: file missing", key);
        continue;
      }
      std::stringstream text;
      text << file.rdbuf();
      m_pagePublishers.push_back(nt.GetStringTopic("/Canary/Pages/" + key).Publish());
      m_pagePublishers.back().Set(text.str());
    }
  }

  // Keep the publishers in a member so they stay alive.
  std::vector<wpi::nt::StringPublisher> m_pagePublishers;
`;
    case "python":
      return `# Save each page's JSON as ${folder}/<key>.json in your robot project
# (${files}), then add this to your robot class (RobotPy 2027).
from pathlib import Path

import ntcore
import wpilib


class MyRobot(wpilib.TimedRobot):
    def __init__(self):
        super().__init__()
        nt = ntcore.NetworkTableInstance.get_default()
        self.page_publishers = []  # keep the publishers: they stop when garbage-collected
        for key in (${keys.length === 1 ? `${list},` : list}):
            publisher = nt.get_string_topic("/Canary/Pages/" + key).publish()
            self.page_publishers.append(publisher)
            page = Path(wpilib.get_deploy_directory()) / "pages" / f"{key}.json"
            try:
                publisher.set(page.read_text(encoding="utf-8"))
            except OSError as e:
                wpilib.report_warning(f"Page {key} not published: {e}")
`;
  }
}
