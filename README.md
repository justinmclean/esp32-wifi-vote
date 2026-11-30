# ESP32 Wi-Fi Vote

An M5Stack CoreS3 that runs a live poll from people's phones. It has its own Wi-Fi network:
join it and a voting page pops up by itself, with no app and no internet. Votes show as bars
on the CoreS3's screen and on everyone's phone.

## How it works

- **Its own network.** The CoreS3 runs an open Wi-Fi network, "CoreS3 vote".
- **The pop-up.** Phones check for internet by fetching a few known addresses. The CoreS3
  answers every address with itself and sends those checks to its voting page, so the phone
  shows its "sign in to network" page with the poll in it. Hotel Wi-Fi uses the same trick.
- **One vote per phone,** which it can change. Results refresh every 2 seconds.

## Run it

Needs [PlatformIO](https://platformio.org). From `firmware/`:

```bash
pio run -t upload
```

Join the Wi-Fi network **CoreS3 vote** on a phone. If the page doesn't pop up, open a
browser and go to any plain `http://` address, such as `http://neverssl.com` (secure
`https://` addresses can't be redirected).

- **Next poll** steps through the polls in `firmware/include/polls.h`: edit them before
  flashing, a question and 2 to 4 answers each.
- **Admin page:** for a one-off poll, open `192.168.4.1/admin` on a phone and enter the admin
  code shown on the CoreS3's screen (new each start), a question and 2 to 4 answers.
- **Reset votes** clears the count. Whichever poll is showing is kept across restarts.

Up to 15 phones can be connected at once, the most the ESP32-S3 allows. Some phones warn that the network has no
internet: choose to stay connected.

Over serial (115200), `log` prints each vote and `shot` sends the screen to
`tools/screenshot.py`.

## Licence

MIT (`LICENSE`).
