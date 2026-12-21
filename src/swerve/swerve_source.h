#pragma once

#include <cstdint>

// Which swerve library the robot runs, so the Swerve and Field pages read the right topics.
//
// A swerve source is the three NT4 topics a swerve library publishes (every one uses the same
// WPILib structs, so the widgets decode them alike):
//   pose           struct:Pose2d
//   speeds         struct:ChassisVelocities (measured, robot-relative)
//   module_states  struct:SwerveModuleVelocity[] (measured, four modules: FL, FR, BL, BR)
// The sources are in the table in swerve_source.cpp: CTRE (Phoenix 6 SwerveDrivetrain telemetry),
// YAGSL, and AdvantageKit (its swerve templates' Logger.recordOutput keys). Adding a library is
// one row there.
//
// A built-in page names a source's topics by role ("@swerve/pose", "@swerve/speeds",
// "@swerve/module_states"); mounting the page resolves them to the active source's. Roles are for
// the built-in pages: custom pages name literal topics, and nothing documents or supports a role
// there (mounting would resolve one, and start the search, all the same).
//
// Which source is active mirrors the Pre-Match page's selectable search
// (auto_selectable/auto_selectable_discovery.h): CTRE until told otherwise. While a page that names
// a role is on screen and the search has not finished, this holds a subscription to every source's
// module-states topic; 500 ms after the first fresh value, the first source in table order whose
// topic has one is latched (CTRE, then YAGSL, then AdvantageKit, whichever published first: a robot
// that logs through AdvantageKit may also publish CTRE's table), the subscriptions are released, and a page built on another source is
// rebuilt. The latch is dropped when NT4 disconnects, because the program that reconnects may be a
// different one.
//
// Cold code, so it is its own translation unit, outside the SRAM-resident objects (see CLAUDE.md).
// The page manager calls the search every main-loop iteration; it reads the table every 20 ms at
// most, and not at all once a source is latched.

// A page topic that names a role ("@swerve/...") rather than a topic.
bool swerve_source_topic_is_role(const char *topic);

// The active source's topic for a role reference; any other topic is returned as it is.
const char *swerve_source_resolve(const char *topic);

// The active source's pose topic (the swerve diagram reads it for the chassis heading).
const char *swerve_source_pose_topic();

// Bumps whenever the active source changes, so a page built on the old one knows to rebuild.
uint32_t swerve_source_generation();

// Starts the search (a no-op once a source is latched or while one runs). Mounting a page that
// names a role calls it before the page's widgets subscribe, so a value the page's own
// subscription fetches counts as fresh.
void swerve_source_begin_search();

// The page manager's per-iteration call while a page that names a role is on screen: runs the
// search, and returns true when the page has to be rebuilt because it was built on an older source
// (seen_generation, from swerve_source_generation()).
bool swerve_source_page_poll(uint32_t seen_generation, uint32_t now_ms);

// Call when such a page leaves the screen: releases the search subscriptions.
void swerve_source_release();

// The NT4 connection dropped: forgets the latch (back to CTRE) and releases the search.
void swerve_source_connection_lost();
