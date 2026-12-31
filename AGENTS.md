# Repository Guidelines

WinStartPlus is a Windows 11 x64 C++20 native Start menu enhancement. Keep changes reversible and keep Windows as the owner of pinned apps. Do not modify the unrelated model assets directory.

## Project Structure

Keep contributor instructions in `AGENTS.md` and add setup and usage instructions to `README.md` when the first runnable code lands. Unless the chosen framework specifies a layout, use these directories as needed.

- `src/` holds application code grouped by feature.
- `tests/` mirrors the source layout. For example, place tests for `src/parser/` in `tests/parser/`.
- `assets/` holds static files used by the application. Keep test-only data in `tests/fixtures/`.

## Development and Verification

Use PowerShell 7 and Visual Studio 2022 or later with the x64 C++ desktop workload, MSVC and Windows SDK 10.0.26100.0. Set VSINSTALLDIR if discovery fails. Run from the repository root.

- `.\build.ps1 -Test` runs layout, persistence, DLL cache cleanup, isolated login startup, offline update and administrator protocol/policy/script target tests. The administrator tests do not install a service; interactive UAC, multi-display and reboot checks are listed in `tests/admin-mode.md`.
- `.\build.ps1 -Resources` builds and runs the offline resource stability suite on Windows 11 with the same x64 toolchain. Run it in an interactive desktop session with the Windows Rich Edit library available. It reads visible window identities, creates hidden dialogs and runs child copies under `build/` to exercise live replacement and rollback. The updater stores temporary backups in the Windows temporary directory. It does not attach to Start. Run `.\build\resource-tests.exe` from the repository root to repeat the test without rebuilding.
- `.\build.ps1` builds the bundled `dist\WinStartPlus.exe`.
- `.\build.ps1 -Drawer` builds and runs the offline mixed layout, persistence and conversion model tests with the same x64 toolchain. It does not attach to Start.
- In a disposable interactive Windows 11 VM only, run `.\tests\local-apps.ps1 -First 21 -Count 100` or `.\tests\local-apps.ps1 -First 21 -Mixed` after setting up the fixtures described in `tests/manual-checks.md`. The test adds local records. Restore the dedicated VM checkpoint after testing.
- `.\dist\WinStartPlus.exe --preview` activates in-memory demo groups on the current desktop. Use a test account for UI tests.
- `.\tests\window.ps1 -Show -Capture` opens Start, captures the visible menu to `build\start.png` and dismisses it. The script expects a Chinese desktop with a primary display at 100% scaling.
- `.\tests\window.ps1 -Cycles 3` checks that the menu opens with the version label and closes correctly. For the longer interactive run, reserve the desktop and use `-Cycles 100`.
- `.\build.ps1 -Probe` builds and runs an optional one-shot XAML inspection of the Chinese Start menu. It records element geometry and local app identifiers in the ignored build directory. Run it only on a test desktop with Start already initialized.
- `.\dist\WinStartPlus.exe --cleanup-dlls` performs a single cleanup of unused UI DLLs for the current user and exits without attaching to Start. See `tests/manual-checks.md` for verification.
- `.\dist\WinStartPlus.exe --exit` disables the enhancement. Verify the version label disappears and previous Start dimensions and pins return.

Desktop regression uses PowerShell 7, UI Automation, System.Drawing, WinForms and the Windows Export-StartLayout cmdlet. Reserve a Chinese Windows 11 test account on a single 100% primary display with at least 850×1032 usable pixels. Run the project EXE first, save a regular menu size and close Start. Keep test output under build/ private.

- `.\tests\performance.ps1 -Cycles 12` measures opening frames after one warm-up with a normal-width panel.
- `.\tests\tray.ps1` checks five tray commands, two separators, the About dialog, login toggle confirmation and command-line exit on the Chinese test desktop and exits the app. Begin with enhancement active, a normal-width menu closed, a saved layout and no Windows startup block. The Run entry must be absent or point to the test EXE. The test restores the initial startup preference.
- `.\tests\tray.ps1 -ExitAndClean` requires administrator enhanced mode to be off, uses the same prerequisites and explicitly selects cleanup. It may restart the current session’s Start host. Verify DLL removal and unchanged layout and startup preference.
- `.\tests\system.ps1 -Scenario All -Repeats 2` checks the saved dimensions during the opening animation and runs continuous drag and resize, edges, first group, resize, groups and appearance. Use `.\tests\system.ps1 -Scenario Stress -Repeats 5` for five continuous passes. Requires 15–40 loose or grouped pins without folders. The script restarts the program and temporarily replaces its layout. Do not touch the pointer during the run.
- `.\tests\system.ps1 -Scenario NoMerge` checks same-group and cross-group drops on tile centers. Run it separately on a disposable test account with 15–40 pins and no folders. Verify the Windows pin export even on failure. Never use the local JSON backup to restore Windows pins.
- `tests/menu-input.ps1` is a helper for these scripts. See tests/manual-checks.md for expected results and recovery.

For documentation changes, run these PowerShell commands from the workspace root.

- `Get-ChildItem -Force` lists files, including hidden configuration.
- `Get-Content -Raw .\AGENTS.md` displays the full guide for review.

Preview the Markdown and check that headings, lists, and paths render correctly. When adding a build or test tool, document its prerequisites and exact commands here. Verify them from a clean checkout.

## Coding Style and Naming

Use spaces for indentation in Markdown and align continuation lines with the list item text. Use lowercase, hyphenated names for new documentation files, such as `local-setup.md`. Format C++ with the repository's `.clang-format` profile.

## Testing Guidelines

Keep the version in `src/version.h`. Test update installation in a separate writable directory under `build/`. Use C++ assertions for model tests. Include a regression test with each bug fix when practical. Record the steps and expected results for manual verification. Do not commit user screenshots, app identifiers, exported layouts or local diagnostics.

## GitHub Releases and Gitee

For every GitHub Release, including prereleases, update `README.md` as part of the release.

- Match the displayed release version to the Git tag and `src/version.h`.
- Update both the download link text and the URL to point to that release's `WinStartPlus.exe` asset.
- Replace the “本次更新” heading and list with the new version and its release notes.

Publish a matching [Gitee release](https://gitee.com/lovemengx/WinStartPlus/releases) for every GitHub Release, including prereleases. The Gitee source mirror syncs Git tags but does not publish releases.

- Verify that the same tag points to the same commit on both platforms.
- Use the same version, title, release notes and prerelease status on both platforms.
- Build once and upload the same files under the same names to both releases, including `WinStartPlus.exe`. Exclude platform-generated source archives from the comparison.

After publishing, verify that the README on GitHub matches the release and that its download link works. Check both public release pages, download each uploaded asset from both platforms and compare its SHA-256 with the original file. Report any missing or mismatched release or asset and mark the release incomplete until both platforms match.

Run the following commands from the repository root on Windows with PowerShell 7.2 or later. The publishing account needs Gitee write access to `lovemengx/WinStartPlus` and a private token with the `projects` scope.

- Run `pwsh -NoProfile -STA -File scripts/set-gitee-token.ps1` on the interactive desktop to configure or rotate the token. Enter it only in the masked local dialog. The script checks access before replacing the current user's DPAPI-encrypted file at `%LOCALAPPDATA%\WinStartPlus-Release\gitee.dpapi`. Processes running as that Windows user can decrypt it. Revoke unused tokens on Gitee.
- Run `pwsh -NoProfile -File scripts/set-gitee-token.ps1 -Check` to verify decryption and repository permissions. Run `pwsh -NoProfile -File tests/gitee-release.ps1` for offline tests with disposable data.
- After publishing GitHub and syncing its tag, set `$tag = 'v0.5.28'` to the intended version. Run `pwsh -NoProfile -File scripts/publish-gitee.ps1 -Tag $tag` for a read-only check. Keep the original GitHub assets under `dist/` or supply `-AssetDirectory` with their directory.
- For an authorized release run `pwsh -NoProfile -File scripts/publish-gitee.ps1 -Tag $tag -Publish`. It creates a matching Gitee release when missing and uploads only missing assets. Rerun after an interruption. Conflicting metadata or files require review. Treat any failure as incomplete.

## Commits and Pull Requests

On Windows x64 with Git for Windows and PowerShell 7.2 or later, run `pwsh -NoProfile -File scripts/install-secret-scan.ps1` once per clone and again after scanner or rule changes. It verifies the Gitleaks 8.30.1 Windows x64 ZIP against a pinned SHA-256 and installs the scanner, rules and pre-commit hook in the local Git hooks directory. Existing unrelated hooks and custom hook paths are left intact. Use `-Archive <path-to-zip>` for an offline installation.

Run `pwsh -NoProfile -File tests/secret-scan.ps1` to test with generated credentials in a disposable repository under `build/`. It accepts the same optional archive. Run `git hook run pre-commit` to check staged changes manually. Review blocked paths or findings before committing. These checks cover staged changes only and may miss secrets, especially in binary files.

所有 Git 提交说明的标题和正文均须使用中文。标题应简明扼要，以动词开头，例如“更新本地开发环境说明”。每次提交聚焦一项改动。

In each pull request, explain the change and its purpose, link related issues, and report verification results. Include before-and-after screenshots for visible interface changes.
