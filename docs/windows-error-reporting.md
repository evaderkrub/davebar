# Windows Error Reporting and the DaveBar crash

**TL;DR** Windows logged the DaveBar crash on December 4, 2026. A local crash dump showed that DaveBar's window library tried to use a window before it was ready. We fixed the library code and rebuilt DaveBar.

## What Windows captured

Windows Error Reporting (WER) is a built-in Windows feature that records application failures and can report them to Microsoft. Windows can also be configured to save a local crash dump, a snapshot of the process that a debugger can inspect. Local dump collection is off by default. When enabled, its default folder is `%LOCALAPPDATA%\CrashDumps`. [WER overview](https://learn.microsoft.com/en-us/windows/win32/wer/windows-error-reporting) · [Local dump settings](https://learn.microsoft.com/en-us/windows/win32/wer/collecting-user-mode-dumps)

At 9:16:11 PM, the Windows Application log recorded an access violation in DaveBar. Three seconds later, `davebar.exe.46684.dmp` appeared in that folder. The timestamp and process ID (46684) tied the dump to this crash. We found no explicit `LocalDumps` registry setting to explain what enabled capture on this PC.

## What broke and how we fixed it

The debugger showed that SDL, the library DaveBar uses to manage windows, was opening a secondary window when Windows delivered a focus change. SDL responded by checking the clipboard. It picked the newest window as the clipboard owner, but that window still lacked its native Windows handle. Reading the handle through a null pointer crashed DaveBar.

We patched SDL's clipboard code to look for a window with a valid handle and skip any window being destroyed. If none is ready, SDL passes a null handle to Windows. DaveBar's build applies the fix to its pinned copy of SDL. [Build patch](../tools/patch_sdl_clipboard.cmake)

All four release tests passed. A targeted check also confirmed that clipboard updates succeeded while SDL was creating both the first window and a secondary window. We relaunched DaveBar and verified that the bar was visible and responding.
