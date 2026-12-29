<p align="center"><img src="docs/d2n/logo.png" alt="D2N" width="160"></p>

# D2N — Mario Kart World on Android

> Personal, unofficial project. Not affiliated with Nintendo, Rustendo or the Banana Native team.

> [!IMPORTANT]
> ### 💬 Support: DEN Discord only
>
> D2N is a **personal, independent** project. All help, questions and bug reports happen on the **[DEN Discord](https://discord.gg/HDtjKcE8SY)** and nowhere else. Please don't ask the Rustendo or Banana Native teams for help with D2N.

## 🎯 Goal

Play **Mario Kart World** right on an **Android** handheld or phone, online on **[Rustendo Network](https://rustendo.network)**, the community server that took over from Nextendo (closed in December 2026).

D2N brings two projects together:

- **[Banana Native](https://github.com/moceure/BananaNative)**, which runs the game **natively** on Android: not an emulator, the game's code runs directly on the device's CPU;
- **the online part of [DEN](https://github.com/Dmr77680/Den2)**, my app first made for Nextendo, which D2N now uses to connect the game to Rustendo.

## 🏁 Purpose

An app **dedicated to a single game**, Mario Kart World, so it can stay as light as possible:

- one setup to polish, tuned for Android handhelds;
- stable online races: what the game prepares the first time on a course is kept, so it no longer freezes mid-session (online servers drop the connection on any long freeze);
- the settings that matter, nothing more.

## 🎮 In the app

- The home screen says what the app is for, with buttons for the **DEN Discord** and **Rustendo**.
- The in-game menu opens with a swipe in from the right edge of the screen, or by holding **−** and **+** together; stray Back events no longer open it during races.
- Devices under 10 GB of RAM get a low-memory mode automatically (experimental).

## ⚠️ Performance disclaimer

D2N runs Mario Kart World natively, but it is very demanding.

- **Minimum (Snapdragon 865 / Adreno 650, 8 GB of RAM, e.g. Retroid Pocket 5):** playable at 25-30 fps on most tracks, dropping to about 20-25 fps on the busiest ones. A steady 30 fps is not reachable at the normal clock speed. On 8 GB devices, Android may close the game after a long session if memory runs out: close other apps before playing. **On 8 GB devices like the Retroid Pocket 5, the whole console may restart by itself during play**, anywhere from a few minutes to about 30 minutes in. Mario Kart World on Android asks for more than these devices are made for (12 to 16 GB of RAM is what such games are expected to need), and other demanding games do the same on this console. It still happens with the fan at maximum, on battery and at the normal clock speed, so no setting in D2N can prevent it. Keep the fan at maximum and expect the odd restart; for online races, use a 12 GB device so you are not dropped mid-race. With 12 GB of RAM the same chip runs at the same speed, but the game is far less likely to be closed.
- **No faster without overclocking on the Retroid Pocket 5:** we tried lowering the game's 3D resolution (down to 1024x576) and the number of lights, using Mario Kart World's own quality settings. Neither made it faster: the chip is held back by the number of objects it has to draw in each frame, not by the resolution, and the game has no setting that reduces them. At the normal clock speed, the speeds above are the most this device can reach.
- **Online on Rustendo:** Rustendo lists the games it supports on [rustendo.network/games](https://rustendo.network/games). **Mario Kart World is not on that list yet**: until it is, its online modes may not work. Offline play (solo races, Grand Prix, time trials...) works as before.
- **Online play:** if your device cannot hold a steady 30 fps in solo races, expect lag in online races, and you may be disconnected. Online play works best on devices that stay at 30 fps.
- **Recommended:** a more powerful device with 12 GB of RAM or more (16 GB is ideal). This is what you need for stable, long sessions and for online play.
- **Overclocking (at your own risk):** D2N was tested on the Retroid Pocket 5 both at its normal clock speed (670 MHz) and with a GPU overclock (905 MHz). The overclock gives a real performance gain, but how much you gain varies with the track you pick. The usual Retroid Pocket 5 overclock only lasts until the next restart: you can turn it on before playing and restart the console afterwards. It is not required, it can make some units unstable, and **I cannot take responsibility for what happens to your device**.

## ✅ What works

- Signing in to Rustendo from the app (you sign in in your browser: D2N never sees your password).
- Matchmaking and full online races worked on Nextendo; on Rustendo they depend on the server supporting the game (see above).
- **The game is capped at 30 fps**, set by default (the recommended setup); see the performance disclaimer above for what each device reaches. **60 fps on screen comes only from Lossless Scaling frame generation** on top of it (optional, needs your own `Lossless.dll`). Changing the frame rate cap is possible, but unsupported: the game is not made to run above 30 here.
- Tested on the **Retroid Pocket 6** (Snapdragon 8 Gen 2, 12 GB of RAM) and the **Retroid Pocket 5** (Snapdragon 865, 8 GB of RAM, at its normal clock speed: a lighter mode turns on by itself, 25-30 fps in most races and the low 20s on the busiest courses, with some water effects and tyre marks hidden).

## 🔑 Requirements

1. **Your own copy of Mario Kart World** (1.8.0 or 1.9.0), dumped from your console. D2N ships no game files.
2. **An Android device** with a Snapdragon chip and at least **8 GB of RAM** (12 GB recommended). 8 GB devices start in a lighter mode by themselves, but they are below what the game needs: expect lower speed and occasional console restarts.
3. **The recommended driver: [Turnip v27.0.0-R3](https://github.com/StevenMXZ/Adreno-Tools-Drivers/releases/tag/v40)**. It works on Adreno 6xx, 7xx and 8xx GPUs, and it is **required on Adreno 6xx devices** like the Retroid Pocket 5: without it, the screen stays black.
4. **A free Rustendo account** with a confirmed e-mail address, for online play (see [Set up your Rustendo account](#-set-up-your-rustendo-account) below).

## 🌐 Set up your Rustendo account

Do this once, before your first online race.

1. **Create your account** on [rustendo.network](https://rustendo.network), then **confirm your e-mail address** with the link Rustendo sends you: online play needs it.
2. **Sign in from D2N:** in **Settings**, **Rustendo** section, sign in (in your browser: D2N never sees your password) and press **Allow**, then turn on **"Play online on Rustendo"**.

Good to know:
- A Rustendo server you host yourself can be set in **Settings**, **Rustendo**, **Server**. Each server keeps its own sign-in.
- For any question about D2N, come to the [DEN Discord](https://discord.gg/HDtjKcE8SY).

## 📥 Install

1. Download the latest **`D2N-v…apk`** from [Releases](../../releases) and install it.
2. Install the recommended driver (see Requirements) and select it for the game in the app.
3. Add your game, then let the app **prepare the shaders** once (or use a shader pack already prepared for your version).
4. Set up your Rustendo account and sign in from D2N (see [above](#-set-up-your-rustendo-account)).
5. Start the game and go online.

**Settings:** there is nothing to set. D2N picks the right settings for your device by itself when the game starts: full quality on 12 GB devices, a lighter mode on 8 GB devices.

**Tip:** the first time on a course the game freezes for a few seconds while it prepares its graphics. They are kept afterwards, even across updates. Race a few courses offline before playing online: they will be ready.

## ☕ Support the project

D2N is free. If you'd like to support me, it's entirely optional: [Ko-fi](https://ko-fi.com/dmrfrance).

## 📜 Credits and license

- **Banana Native** by moceure and its contributors: the core that runs the game on Android. Its original README is kept in [README.banana-native.md](README.banana-native.md).
- **DEN**: the online part, first made for Nextendo.
- **[Rustendo Network](https://rustendo.network)**: the community online server D2N plays on.
- **Nextendo**: the community network D2N first played on (closed in December 2026).

D2N is licensed under **GPL-3.0-or-later**, like Banana Native (see [LICENSE](LICENSE) and [android/NOTICE.md](android/NOTICE.md)). The complete source code is in this repository. Mario Kart World and Nintendo Switch 2 are trademarks of Nintendo; no game files are distributed here.
