# Spotify record player

A little record player for your desk. While your Spotify plays, a round screen shows a spinning vinyl record with the real album artwork as its label. You can control the music from it too.

It runs on the [M5Stack StopWatch](https://thepihut.com/products/m5stack-stopwatch-dev-kit-esp32-s3), a small gadget with a round touchscreen and two side buttons.

- **Play something** on any device, and the record appears and spins.
- **Change the song**, and the artwork flips over to the new one.
- **Pause**, and the record winds down until the artwork is upright. The screen goes dark after 20 seconds.
- **The title and artist** curve round the top on each new song, then fade. Letters the font doesn't have, such as Japanese ones, are left out.

## Controls

| Do this | While a record plays | While it's paused or dark |
| --- | --- | --- |
| Tap the screen | Pause | Paused: carry on. Dark: show the last record |
| Blue button (right) | Skip | Play |
| Yellow button (left) | Once: back to the start. Twice: the previous song. Once is enough in the first 2 seconds | The same when paused. Dark: show the last record |
| Hold a side button | Rewind or fast-forward, 10 seconds at a time. Let go to play from there | Nothing |
| Hold the screen | Show the title and artist | The same |
| Slide round the edge | Volume | Volume when paused |

Play carries on from whichever device you paused on. Spotify forgets that after a while, and then you need to start the music on your phone or computer. If you have an Echo Dot or similar, the record player can start your last music on it instead. Set-up asks for its name.

## What you need

- an [M5Stack StopWatch](https://thepihut.com/products/m5stack-stopwatch-dev-kit-esp32-s3), which The Pi Hut sells
- a USB-C cable that carries data, because some only charge
- Spotify Premium
- 2.4GHz Wi-Fi, which most home Wi-Fi includes, without a sign-in page
- a computer with [Node.js](https://nodejs.org) 18 or newer, and the [Arduino IDE](https://www.arduino.cc/en/software), the free app that sends code to the StopWatch

It was made and tested on a Mac. The same steps should work on Windows and Linux, but nobody has tried them yet.

## Set-up

Allow about half an hour. You only do steps 1 to 3 once.

### 1. Get the code

On [this project's GitHub page](https://github.com/alystarr/spotify-record-player), click **Code > Download ZIP**, then unzip it.

### 2. Make a free Spotify developer app

This gives you an ID that lets the record player ask Spotify what's playing. Everyone needs their own.

1. Open the [Spotify developer dashboard](https://developer.spotify.com/dashboard) and log in with your usual Spotify account.
2. Click **Create app**, and give it any name and description.
3. Under **Redirect URI**, add exactly this:

   ```
   http://127.0.0.1:8888/callback
   ```

4. If it asks which APIs you plan to use, tick **Web API**.
5. Accept the terms and click **Save**.
6. Copy the **Client ID**. You don't need the Client Secret, so leave that hidden.

### 3. Set up the Arduino IDE

1. Open the Arduino IDE's **Settings** (**File > Preferences** on Windows and Linux) and paste this into **Additional boards manager URLs**:

   ```
   https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json
   ```

2. Open **Tools > Board > Boards Manager**, search for **M5Stack** and install it (version 3.3.7 or newer).
3. Open **Tools > Manage Libraries**, then install **M5Unified** and **M5GFX**. Say yes if it offers to install anything they need.

### 4. Add your Wi-Fi and Spotify sign-in

Open Terminal (or Command Prompt) in the project folder and run:

```
node record/set-up.mjs
```

It asks for your Wi-Fi details and Client ID, then for you to sign in to Spotify in your browser.

It also asks for a speaker, which is optional. If nothing is paused when you press play, the record player starts your last music on that speaker. Type its name as it appears in Spotify's list of devices, or press Enter to skip. It's been tested with an Echo Dot. A sleeping one can take up to a minute to answer, so the screen says "Waking your speaker". Tap to call it off.

Everything is saved in `record/secrets.h` on your computer. **Keep that file to yourself.** Git ignores it, but if you copy or zip the folder for someone else, delete it from the copy first. The next step also puts your details on the StopWatch, so anyone who took it could, with some effort, read your Wi-Fi password from it.

### 5. Load it

1. In the Arduino IDE, choose **File > Open** and pick `record/record.ino`.
2. Plug in the StopWatch. Hold its power button for about 2 seconds, until the green light comes on, then let go.
3. Choose **Tools > Board > M5Stack > M5StopWatch**, then pick the StopWatch under **Tools > Port**.
4. Click the **Upload** arrow. The first time takes a few minutes.
5. If the screen stays dark, click the power button once.

It should say "Connecting to Wi-Fi", then either show the record or say "Ready!"

## If something goes wrong

| What you see | What to do |
| --- | --- |
| "INVALID_CLIENT: Invalid redirect URI" in the browser | The redirect URI in the Spotify dashboard must match step 2 exactly, including `http` and `127.0.0.1`. |
| "INVALID_CLIENT: Invalid client" in the browser | The Client ID is wrong. Press **Ctrl+C**, then do step 4 again. If it doesn't ask for the ID, delete `record/secrets.h` first. |
| No port in the Arduino IDE's list | Try another cable, then hold the power button until the green light comes on. |
| "Your Wi-Fi and Spotify sign-in are missing" in red | Do step 4, then upload again. |
| "Sketch too big" in red | Choose a bigger app size under **Tools > Partition Scheme**, then upload again. |
| "Not enough memory" on the screen | If there's a **PSRAM** option in the **Tools** menu, make sure it isn't disabled, then upload again. |
| "Can't join your Wi-Fi" | Do step 4 again, checking the name and password, then upload. |
| "Can't reach Spotify" | Check that your internet is working. It keeps trying by itself. |
| "Time to sign in again" | Sign-ins last six months. Do step 4 again, then upload. |
| "Play something on Spotify first" | There's nothing paused to carry on with. Start some music on your phone or computer. |
| "Can't carry on playing there" | The device you paused on didn't accept it. Press play on that device instead. |
| "Can't find your speaker" | Play something on it once from Spotify. If that doesn't help, do step 4 again, checking its name, then upload. |
| "Your speaker didn't answer" | Play something on it from Spotify, then use the controls as usual. |
| A plain orange label | It's an advert or Spotify's DJ talking, or the artwork couldn't be fetched. |
| Dark while music is playing | Click the power button once to restart it, and read what it says. |

For more detail, open **Tools > Serial Monitor** in the Arduino IDE and set the speed to 115200. It never shows your password or sign-in.

## Changing things

The settings are at the top of `record/record.ino`: artwork size, vinyl marks, titles, speed, wind-down, brightness, how soon it goes dark and a few more. Change one and upload again.

To change your Wi-Fi or speaker, do [step 4](#4-add-your-wi-fi-and-spotify-sign-in) again, then upload.

## Licence and credits

The code is under the [MIT licence](LICENSE), so you can use it, change it and share it.

The words on the screen use [Fredoka](https://github.com/hafontia/Fredoka-One), which has its own licence, the [SIL Open Font License](record/font-licence.txt). This is a personal project, not made or endorsed by Spotify or M5Stack.
