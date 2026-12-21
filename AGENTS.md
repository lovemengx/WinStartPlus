# Repository Guidelines

WinStartPlus is a Windows 11 x64 C++20 native Start menu enhancement. Keep changes reversible and keep Windows as the owner of pinned apps. Do not modify the unrelated model assets directory.

## Project Structure

Keep contributor instructions in `AGENTS.md` and add setup and usage instructions to `README.md` when the first runnable code lands. Unless the chosen framework specifies a layout, use these directories as needed.

- `src/` holds application code grouped by feature.
- `tests/` mirrors the source layout. For example, place tests for `src/parser/` in `tests/parser/`.
- `assets/` holds static files used by the application. Keep test-only data in `tests/fixtures/`.

## Development and Verification

Use PowerShell 7 and Visual Studio 2022 or later with the x64 C++ desktop workload, MSVC and Windows SDK 10.0.26100.0. Set VSINSTALLDIR if discovery fails. Run from the repository root.

- `.\build.ps1 -Test` runs layout and persistence tests.
- `.\build.ps1` builds the bundled `dist\WinStartPlus.exe`.
- `.\dist\WinStartPlus.exe --preview` activates in-memory demo groups on the current desktop. Use a test account for UI tests.
- `.\tests\window.ps1 -Show -Capture` opens Start, captures the visible menu to `build\start.png` and dismisses it. The script expects a Chinese desktop with a primary display at 100% scaling.
- `.\tests\window.ps1 -Cycles 3` checks that the menu opens with the version label and closes correctly. For the longer interactive run, reserve the desktop and use `-Cycles 100`.
- `.\build.ps1 -Probe` builds and runs an optional one-shot XAML inspection of the Chinese Start menu. It records element geometry and local app identifiers in the ignored build directory. Run it only on a test desktop with Start already initialized.
- `.\dist\WinStartPlus.exe --exit` disables the enhancement. Verify the version label disappears and previous Start dimensions and pins return.

For documentation changes, run these PowerShell commands from the workspace root.

- `Get-ChildItem -Force` lists files, including hidden configuration.
- `Get-Content -Raw .\AGENTS.md` displays the full guide for review.

Preview the Markdown and check that headings, lists, and paths render correctly. When adding a build or test tool, document its prerequisites and exact commands here. Verify them from a clean checkout.

## Coding Style and Naming

Use spaces for indentation in Markdown and align continuation lines with the list item text. Use lowercase, hyphenated names for new documentation files, such as `local-setup.md`. Format C++ with the repository's `.clang-format` profile.

## Testing Guidelines

Use C++ assertions for model tests. Include a regression test with each bug fix when practical. Record the steps and expected results for manual verification. Do not commit user screenshots, app identifiers, exported layouts or local diagnostics.

## Commits and Pull Requests

No Git history is available to establish a commit style. Use short, imperative subjects such as `Document local setup`. Keep each commit focused on one change.

In each pull request, explain the change and its purpose, link related issues, and report verification results. Include before-and-after screenshots for visible interface changes.
