# BerryBeep

**BerryBeep** is a native, unofficial **Beeper** client for BlackBerry 10 devices. It connects directly to your Beeper account over Matrix with full end-to-end encryption (Olm/Megolm) and brings all your messaging networks into a native Cascades experience — no PC bridge or self-hosted server required.

> [!NOTE]
> **Disclaimer:** BerryBeep is an independent, unofficial open-source project and is not affiliated with, endorsed by, or supported by Beeper, Automattic, Matrix.org, or BlackBerry. All product names, logos, and trademarks are the property of their respective owners. Use at your own discretion.

## 📱 Screenshots

<table>
  <tr>
    <td align="center"><img src="screenshots/ss1.png" alt="Screenshot 1" width="220" /></td>
    <td align="center"><img src="screenshots/ss2.png" alt="Screenshot 2" width="220" /></td>
    <td align="center"><img src="screenshots/ss3.png" alt="Screenshot 3" width="220" /></td>
    <td align="center"><img src="screenshots/ss4.png" alt="Screenshot 4" width="220" /></td>
  </tr>
  <tr>
    <td align="center"><img src="screenshots/ss5.png" alt="Screenshot 5" width="220" /></td>
    <td align="center"><img src="screenshots/ss6.png" alt="Screenshot 6" width="220" /></td>
    <td align="center"><img src="screenshots/ss7.png" alt="Screenshot 7" width="220" /></td>
    <td align="center"><img src="screenshots/ss8.png" alt="Screenshot 8" width="220" /></td>
  </tr>
  <tr>
    <td align="center"><img src="screenshots/ss9.png" alt="Screenshot 9" width="220" /></td>
    <td align="center"><img src="screenshots/ss10.png" alt="Screenshot 10" width="220" /></td>
    <td align="center"><img src="screenshots/ss11.png" alt="Screenshot 11" width="220" /></td>
    <td align="center"><img src="screenshots/ss12.png" alt="Screenshot 12" width="220" /></td>
  </tr>
  <tr>
    <td align="center"><img src="screenshots/ss13.png" alt="Screenshot 13" width="220" /></td>
    <td align="center"><img src="screenshots/ss14.png" alt="Screenshot 14" width="220" /></td>
    <td align="center"><img src="screenshots/ss15.png" alt="Screenshot 15" width="220" /></td>
    <td align="center"></td>
  </tr>
</table>

---

## ✨ Key Features

- **Direct Beeper Cloud & E2EE Support:** Connects directly to Beeper's Matrix backend using your Beeper email and Recovery Code, with native Olm/Megolm end-to-end encryption and modern TLS (`Mbed TLS` + `libcurl`).
- **Multi-Network Tabbed UI:** Dedicated tab for each connected network (WhatsApp, Telegram, Signal, Instagram, Facebook Messenger, Discord, Slack, X, LinkedIn, Google Messages, Google Chat, Matrix, LINE, Tumblr, and more).
- **Custom Themes & Dark Mode:** Global Dark Mode plus customizable per-network color palettes (primary color, chat background, bubbles, and unread badges).
- **BlackBerry Hub Integration & Headless Service:** Native background sync service (`BerryBeepUIService`) delivers real-time messages directly to dedicated BlackBerry Hub accounts with Hub Card preview support.
- **Rich Messaging & Media:** Send and receive text, replies, reactions, edits, deletes, message forwarding, photos, WebP stickers, videos, documents, Ogg/Opus voice notes, link previews, and interactive map locations.
- **System-Wide Share Target:** Share text, URLs, photos, videos, files, and contacts from any BlackBerry 10 app directly into one or multiple chats.
- **Responsive Active Frame:** Adapts across 4-up and 8-up Active Frame sizes on all BB10 devices, cycling through unread chats with avatar, network badge, and pager indicator, plus an optional **Active Frame Privacy** mode.
- **BlackBerry 10 Utilities:** Sync chat profile pictures to native BB10 Contacts, optional system emoji update (on rooted devices), and BlackBerry Classic trackpad focus settings.

---

## 🚀 Beeper Setup Guide

### 1. Prepare Your Beeper Account
Before signing in on BlackBerry 10, set up your account using the official **Beeper** app (Desktop, Android, or iOS):

1. Create or sign in to your **Beeper** account.
2. Link the messaging networks you want to use (WhatsApp, Telegram, Instagram, Signal, etc.).
3. Open **Settings → Security → Recovery Code** in Beeper and save your **Recovery Code** somewhere accessible. You will need it to decrypt your end-to-end encrypted messages on BlackBerry 10.

### 2. Install BerryBeep on BlackBerry 10
1. Download the latest `.bar` package from the [Releases](https://github.com/adem-zengin/BerryBeep/releases) page.
2. Sideload the `.bar` file onto your BlackBerry 10 device using **Sachesi**, **DBBT**, or `blackberry-deploy`.

### 3. Sign In & Unlock Encryption
1. Launch **BerryBeep** — the **Accounts** setup screen opens automatically on first launch (you can reopen it anytime from the top swipe-down menu under **Accounts**).
2. Enter your **Beeper email address** and tap to request a verification code.
3. Check your email, enter the **verification code**, and sign in.
4. Paste your **Beeper Recovery Code** to restore your encryption key backup and unlock encrypted chats.

### 4. Choose Networks & Sync
1. Once your connected networks are listed, toggle on the ones you want to appear as tabs in BerryBeep.
2. Tap **Sync Now** to perform the initial synchronization.
3. Confirm that the **Background Service** status is active so you receive live notifications in the BlackBerry Hub.

---

## 📦 Third-Party Libraries & Licenses

This project includes and links against the following open-source third-party libraries. Full license texts are preserved in their respective directories under `third_party/`.

| Library | Version | Purpose | License | Copyright / Attribution |
| :--- | :--- | :--- | :--- | :--- |
| **[Olm](https://gitlab.matrix.org/matrix-org/olm)** | 3.2.16 | Matrix end-to-end encryption (Olm / Megolm) | Apache-2.0 | Matrix.org Foundation & contributors (`third_party/olm-3.2.16/LICENSE`) |
| **[Mbed TLS](https://github.com/Mbed-TLS/mbedtls)** | 2.28.9 | TLS & cryptographic primitives | Apache-2.0 *(dual Apache-2.0 / GPL-2.0-or-later)* | Mbed TLS Contributors (`third_party/mbedtls-2.28.9/LICENSE`) |
| **[libwebp](https://chromium.googlesource.com/webm/libwebp)** | 1.4.0 | WebP image & sticker decoding | BSD 3-Clause | Copyright (c) 2010, Google Inc. (`third_party/libwebp-1.4.0/COPYING`) |
| **[Opus](https://opus-codec.org/)** | 1.4 | Audio codec for voice messages | BSD 3-Clause | Copyright 2001–2011 Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, Timothy B. Terriberry, CSIRO, Gregory Maxwell, Mark Borgerding, Erik de Castro Lopo (`third_party/opus-1.4/COPYING`) |
| **[opusfile](https://github.com/xiph/opusfile)** | 0.12 | Ogg Opus audio decoding | BSD 3-Clause | Copyright (c) 1994–2013 Xiph.Org Foundation and contributors (`third_party/opusfile-0.12/COPYING`) |
| **[libogg](https://xiph.org/ogg/)** | 1.3.5 | Ogg bitstream container support | BSD 3-Clause | Copyright (c) 2002, Xiph.org Foundation (`third_party/libogg-1.3.5/COPYING`) |
| **[Leaflet](https://leafletjs.com/)** | 1.9.4 | Interactive map view for location messages | BSD 2-Clause | Copyright (c) 2010–2023 Vladimir Agafonkin, (c) 2010–2011 CloudMade |

## 📄 License

BerryBeep is licensed under the **MIT License** — see the [LICENSE](LICENSE) file for details.
