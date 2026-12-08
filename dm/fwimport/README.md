# fwimport: the optional imports (Mii faces, encrypted NSP / XCI)

Mario Kart 8 Deluxe draws Mii heads from the console's MiiModel system data (0100000000000802), which is part of the Switch firmware, not of the game. D2N does not
carry it. A player who wants the real Mii heads can give the app their own console's `prod.keys` and firmware `.zip` once (Settings › Advanced › Mii heads, or the
message shown when Mario Kart 8 Deluxe starts without them). This library reads the firmware with those keys and writes the MiiModel files into the app's own
storage (`files/firmware/miimodel`); the host mounts them in place of its blank stand-in (`dm/host/hle_fs.c` sysdata_real_mii). The keys are read into memory
for the import only: the app keeps no copy of them and never logs them. Nothing here ships keys or firmware.

The same library makes an encrypted NSP or an XCI (also .nsz / .xcz) into a .nup with the player's own keys (`GameImport.java`, `NxImport.java`: Peanuts' importer JNI, renamed). For that use the app keeps the player's `prod.keys` in its private storage (`files/keys/prod.keys`), as the player agrees to in the message, so it asks once; it is never logged.

The sources are Peanuts Native's importer (`dm/peanuts/import` at 0.1.11), MIT, used as they are; `nx_icon_stub.c`, `fwimport_jni.c` and `CMakeLists.txt` are D2N's.
The importer's own notes mention Peanuts' other files; they are not part of D2N.

```
MIT License

Copyright (c) 2026 seedds
Copyright (c) 2026 Swap2-Native contributors
Copyright (c) 2026 EddizEge (file-backed memory pools, from Anka Native)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
