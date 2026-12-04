# ESP32 Wi-Fi Camera Finder

An M5Stack CoreS3 that finds Wi-Fi cameras nearby, such as one hidden in a holiday rental,
then helps you walk to it. It just listens: it joins no network and sends nothing.

| Found | Following it |
|---|---|
| ![](docs/list.png) | ![](docs/follow.png) |

## How it works

- **Headers aren't encrypted.** Wi-Fi encrypts what is inside each frame, but not the
  header: who sent it, which way it is going (to the router: upload; from it: download),
  and how big it is.
- **Cameras upload steadily.** A camera streaming to the cloud uploads minute after minute
  and downloads very little. Phones, laptops, speakers and TVs mostly download, or upload
  only for a while.
- **It adds it up.** The CoreS3 listens to channels 1 to 13 in turn and adds up each
  device's upload and download. A device that uploads in most listens, well over what it
  downloads, is a likely camera.
- **The maker helps.** The first half of a fixed address is the maker's ID
  (`firmware/src/makers.h`, 58 makers). Hikvision, Dahua, Wyze, Arlo, Ring and other
  camera makers count towards a camera. Phones and laptops (Apple, Samsung, Intel, or a
  random address) uploading steadily are shown as **uploading**, like a video call or a
  backup. One uploading as hard and as steadily as a camera (at least 10 KB/s, in most
  listens) is shown as a **possible camera**, as an old phone can be used as one. A video
  call can look the same, so check it.
- **Following.** Tap a device and the CoreS3 stays on its channel and shows its signal
  strength, with Warmer and Colder. Higher is closer.

### How good is it?

Tested with a fake camera (below) uploading 50 KB/s: it showed as a likely camera within
about 20 seconds, at 30 to 38 KB/s (it misses frames while it is on other channels).
Real cameras upload about 30 to 500 KB/s, depending on resolution and how much the scene
moves.

What it can't see:

- **Two-antenna devices.** The ESP32-S3 has one antenna and can only read frames sent with
  one spatial stream. Cheap cameras and gadgets use one; most phones and laptops use two,
  so they rarely show up at all.
- **5 GHz and Wi-Fi 6.** The ESP32-S3 has no 5 GHz radio and can't decode Wi-Fi 6 frames.
  Most cheap cameras are 2.4 GHz Wi-Fi 4.
- **Cameras that don't use Wi-Fi.** Cameras that record to a card or use a cable send
  nothing.
- **Motion-only cameras.** Some only upload when they see movement: wave at the spot you
  suspect.

## Privacy

Addresses are scrambled with a random number picked at each start and kept only in memory.
Nothing inside the frames is read: only their header, size and direction.

## Run it

Needs [PlatformIO](https://platformio.org). From `firmware/`:

```bash
pio run -t upload
```

It shows a verdict after about 20 seconds. Tap a device to follow it, and **Back** to
return to the list.

Over serial (115200), `log` prints the devices and frames heard on each channel every 5
seconds, `shot` sends the screen to `tools/screenshot.py`, and `tap X Y` touches the screen
there.

### A fake camera to test it

`tools/fake-camera` runs on a second device: an M5Stack Cardputer or another CoreS3. It
sends the strongest network nearby (your own router) about 50 KB/s of junk data frames,
without joining it, so it looks like an ESP32 camera uploading. The Cardputer's G0 button,
or a tap on the CoreS3's screen, turns the upload off and on, like a motion camera. From
`tools/fake-camera/`, for a Cardputer:

```bash
pio run -t upload
```

For a CoreS3:

```bash
pio run -e m5stack-cores3 -t upload
```

### The maker table

To rebuild it, download the IEEE list (3.9 MB) and run `tools/makers.py`:

```bash
curl -L -o data/oui.csv https://standards-oui.ieee.org/oui/oui.csv
```

```bash
python3 tools/makers.py data/oui.csv
```

## Licence

MIT (`LICENSE`).
