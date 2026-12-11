// eatlead launcher - the updater's part of startup

#pragma once

#include <thread>

#include <rex/app/title_app.h>
#include <rex/cli.h>

#include "core/paths.h"
#include "launcher_window.h"

namespace eatlead::launcher {

// Under Recomp Launcher (paths.recomp_launcher) none of these touch the network or .update: the
// launcher updates the game, and two updaters must never work on one folder.

/**
 * Before the title: finishes or undoes an interrupted update, honours updater.rollback_on_next_start,
 * offers a rollback after repeated failed starts, and offers an update found by the last check.
 * Returns true when the program restarted itself and this copy should shut down.
 */
bool RunStartupUpdates(rex::app::TitleApp& app, LauncherWindow& window, const LauncherPaths& paths,
                       const rex::CLIArgList& args);

/**
 * Starts this program again with the same arguments, less the one-shot requests this copy handled.
 * The caller then shuts this copy down.
 */
bool RestartWithSameArgs(const rex::CLIArgList& args);

/** Starts the background update check for the next start, when it's due and allowed. */
void StartBackgroundCheck(const LauncherPaths& paths);

/** Whether a previous version is kept to roll back to (CanRollback). */
bool PreviousVersionKept(const LauncherPaths& paths);

/** Marks a new version healthy once the title has run for a minute. Stop it at shutdown. */
std::jthread StartHealthTimer(const LauncherPaths& paths);

}  // namespace eatlead::launcher
