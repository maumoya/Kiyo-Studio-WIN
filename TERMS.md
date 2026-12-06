# kiyoctl for Windows: terms of use

Terms version 2. Read this before you download, build or run it. Use it only if you agree.

WHAT THIS SOFTWARE DOES
- kiyoctl changes the settings of a Razer Kiyo camera on Windows (focus, exposure, white balance, zoom and the other camera controls) through Windows' own camera APIs.
- Kiyo Studio (`kiyo-studio.exe`) is a window over kiyoctl: it shows a live camera preview and runs kiyoctl for every change you make.
- kiyo-sharp reads camera frames to score sharpness for `autofocus` and `straight`. Every frame (in kiyo-sharp and in Kiyo Studio's preview) is processed on this PC and thrown away; none is saved.

WHAT THIS SOFTWARE DOES NOT DO
- It does not sell anything: no ads, no purchases, no subscriptions, no paid features.
- It does not inject data, text, prompts or code into other apps, websites or AI tools.
- It does not download, upload, copy or transfer your personal data. Camera frames never leave this PC.
- It has no telemetry, no analytics, no tracking and no profiling of any kind, and no account.
- It never goes online (Kiyo Studio's CHECK FOR UPDATES only opens the GitHub releases page in your browser when you click it). It installs no driver, needs no admin rights and writes no registry keys, services or scheduled tasks.

NO LIABILITY
This is free, open-source software under the MIT License, provided "as is", without warranty of any kind. You use it at your own risk. To the fullest extent the law allows, the author, Mauricio Alonso Moya Tapia, is not liable for any claim, damage, loss or other liability (legal, civil or of any other kind) that comes from using it, from being unable to use it, or from anything connected with it.

TRADEMARKS
- "Razer", "Kiyo" and every Razer name, logo and image belong to Razer Inc. This is an independent tool, not made, endorsed or supported by Razer. Any use of Razer's names only says which camera it works with, and all those rights stay with Razer Inc.
- "Windows" belongs to Microsoft Corporation. This software has no link to Microsoft.

REMOVE EVERYTHING
You can remove it all at any time: stop a running `kiyoctl watch` (Ctrl-C), delete the folder with `kiyoctl.exe`, `kiyo-sharp.exe` and `kiyo-studio.exe`, and delete `%USERPROFILE%\.kiyoctl` (your saved settings, the only file kiyoctl writes), any `%USERPROFILE%\.kiyoctl-<name>` profile files and `%USERPROFILE%\.kiyo-studio` (Kiyo Studio's window settings). The README lists the same steps.
