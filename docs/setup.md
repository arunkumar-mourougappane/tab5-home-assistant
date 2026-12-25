# Setting up a panel

How to take a flashed Tab5 to a working Gundam Tab: flash it, join its Wi-Fi from a phone, fill in a page, done.
No Wi-Fi name, password or token is compiled into the firmware; you enter them in your browser, where pasting works.

**About the pictures.** The three panel screens are captured from the real firmware. The phone-page pictures are the real
page (`assets/web/setup.html`) rendered against a stand-in server with **made-up example data**: networks, the address
`192.168.1.10`, the Home Assistant version and counts, the rooms and the panel name are examples, not a real home.
The panel's Wi-Fi name and password are random each time setup starts.

## What you need

- A Tab5 and a USB-C cable to your computer.
- [PlatformIO](https://platformio.org/) (CLI or the VS Code extension) on that computer.
- A phone (or a computer) with a browser. The page is plain http, so it works in Safari and Chrome without a secure page.
- Home Assistant reachable from your home Wi-Fi at an `http://` address. `https://` is not supported yet.
- A 2.4 GHz Wi-Fi network. The panel's radio does not join 5 GHz-only networks.
- A long-lived access token from Home Assistant (step 3 below says where). You can create it before you start.

## 1. Flash the panel

```sh
pio run -e panel -t upload     # build and flash
pio device monitor -b 115200   # optional: serial log
```

Add `--port <device>` if more than one serial device is attached, and stop the monitor before flashing (only one program can
hold the port). The first build downloads the pinned platform and libraries, so it takes a while.

On first start the panel has no saved settings. The start-up screen says so and hands over to the setup screens.
A panel that already has settings goes straight to its home screen; to set one up again, see [Changing things later](#changing-things-later).

## 2. Join the panel's Wi-Fi

The panel starts its own Wi-Fi network, `Gundam-Setup-XXXX`, protected by a random password of three words and a number.

![Panel, step 1 of 3: Scan the code to join this Wi-Fi network, with the network name, the password and a QR code](images/setup/panel-1-join.png)

Scan the QR code with your phone's camera and accept the "join network" prompt, or join the network by hand in the phone's
Wi-Fi settings. The password on the screen is the only proof you need to be in the room: there is no PIN.

When the phone joins, the screen moves on by itself:

![Panel, step 2 of 3: Phone connected, with a second QR code for http://192.168.4.1](images/setup/panel-2-open-page.png)

Scan the second code, or type `http://192.168.4.1` in Safari or Chrome. **Nothing pops up on your phone. That is normal**:
the panel deliberately does not open a captive-portal window, because that window is a cut-down browser with no camera or
photo picker and some phones drop the network when you dismiss it.

Once the page opens, the panel shows that someone is setting it up, and you can put the phone down in front of you:

![Panel, step 3 of 3: Someone is setting up this panel](images/setup/panel-3-in-progress.png)

## 3. Fill in the setup page

Four steps, one column. The bar at the top shows where you are, and **Continue** stays disabled until a step has passed.

### Step 1 of 4: Wi-Fi

![Setup page, step 1: Join your home Wi-Fi, with nearby networks, name and password fields](images/setup/2-wifi-joining.png)

Pick your home network from the list (the panel scanned for them when setup started; **Scan again** looks again), or type
the name. Enter the password (**Show** reveals it; leave it blank for an open network), then **Join this network**.

Your phone may drop off the panel's Wi-Fi for a few seconds while the panel joins your network and changes channel. The
page reconnects by itself and gives up after about 20 seconds.

![Setup page, step 1: Joined, with the signal strength](images/setup/3-wifi-joined.png)

If it says the password is wrong or the network was not found, fix it and join again.

### Step 2 of 4: Home Assistant

First create a token in Home Assistant: your profile, **Security**, **Long-lived access tokens**, **Create token**. Then, here:

1. Enter the address, for example `http://192.168.1.10:8123` (the form is `http://`, never `https://`).
2. Paste the token, or use **Scan the QR code from a photo**: Home Assistant shows a QR code when it creates the token. Take
   a screenshot of it and choose that picture. The code is read in your browser; nothing is uploaded.
3. **Test connection**. The panel connects, signs in and counts what it finds.

![Setup page, step 2: Connected, with the Home Assistant version and counts of areas, devices and entities](images/setup/5-ha-connected.png)

If Home Assistant answers but does not accept the token, the page says so and asks for a new one:

![Setup page, step 2: Home Assistant refused this token](images/setup/4-token-refused.png)

An address that nothing answers is reported as unreachable. Check that Home Assistant is running and that the panel and
Home Assistant are on the same network.

### Step 3 of 4: Devices

![Setup page, step 3: devices grouped by room, all ticked](images/setup/6-devices.png)

Home Assistant's areas become rooms. Everything the panel can show is ticked; untick what you do not want, or use **Select
all** and **Clear** per room. A line below counts what was left out on purpose (diagnostic entities, unavailable devices,
trackers). On a panel that already has a layout, a card at the top offers **Keep my layout and save**, which changes only the
Wi-Fi and Home Assistant details and leaves your devices, rooms and names as they are.

### Step 4 of 4: Finish

![Setup page, step 4: panel name, start screen, clock timer and a summary](images/setup/7-finish.png)

- **Panel name**: shown at the top left of the panel (optional, up to 40 characters).
- **Start screen**: Home or Clock.
- **Show the clock after**: Never, 1, 5 or 15 minutes without a touch. The panel then shows the clock and dims; a touch wakes it.

**Save and start** writes the settings and restarts the panel.

![Setup page, saved: the panel is restarting and starts in about 20 seconds](images/setup/8-saved.png)

The panel starts in about 20 seconds. Close the page and switch your phone back to its usual Wi-Fi.

## 4. What you get

The panel opens on the home screen, with a card per room. The Settings sheet (Display, Setup, About, Devices) holds the
rest. The control sheets and what each device type offers are described in
[03-ux-spec.md](design/03-ux-spec.md); the mockups are in [../mockups/](../mockups/README.md).

## When something goes wrong

The panel stays on the start-up screen and says what is wrong, what it is doing about it, and what you can do:

| Card | Meaning | What to do |
|---|---|---|
| Can't join *your network* | Wi-Fi is off, out of range, or its password changed | Check the router. The panel retries every 24 s; **Try now** retries at once. If you changed the Wi-Fi password, choose **Set up again** |
| No answer from *your address* | Wi-Fi works, but Home Assistant did not answer | Check that Home Assistant is running. The panel keeps trying and your layout is kept. If the address changed, choose **Set up again** |
| Home Assistant refused the token | The token was deleted or replaced | Create a new long-lived token and choose **Set up again**, or choose **Scan new token** and hold the token's QR code in front of the panel's camera. Your layout is kept |

A panel never opens its setup network on its own; only **Set up again** (or a new, unconfigured panel) does.

## Changing things later

Everything below is on the **Setup** tab of the Settings sheet.

- **Set up again** restarts into the setup flow above. Asks once; your layout is kept.
- **Set up from a computer**: off by default. Turn it on and the panel shows a 6-digit PIN and its address
  (`http://gundam-XXXX.local` and the IP address). Open that address from a computer on the same network, enter the PIN, and the
  same page opens at the devices step, because the Wi-Fi and Home Assistant details are already saved. The PIN changes each time you turn
  it on, five wrong tries turn the service off, and it turns itself off after 10 minutes. The `.local` name can take about 5 seconds to
  resolve on a Mac; the IP address is immediate.
- **Devices** shows or hides devices on the panel itself. New devices are added from the computer page.
- **Erase everything** deletes the Wi-Fi details, token, devices and layout from the panel. It asks first and cannot be undone;
  Home Assistant itself is not changed. The panel then returns to setup mode.

## What has and has not been tried

The flow was walked end to end on an iPhone (join with no pop-up, page in Safari, QR from a screenshot, test, save). Android and
Windows are expected to behave the same and have not been tried. The configuration is stored in the board's flash **unencrypted**:
anyone with the panel and a USB cable can read it, so use a token you can revoke in Home Assistant. The full design, the HTTP
interface and what is still open are in [07-provisioning.md](design/07-provisioning.md).
