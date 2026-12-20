# Rendering a world

| World | Folder | Release render |
| --- | --- | --- |
| 001 The grazing plain | `worlds/world001` | `./render.sh 1 8` |
| 002 Rain on a new continent | `worlds/world002` | `./render.sh 3 8` |

Every world works the same way; the steps below use World 001 as the example.

Each world is one C program that simulates the world and draws every frame,
piped into ffmpeg. No GPU needed.

## 1. Install what it needs (Debian/Ubuntu)

```
sudo apt-get update
sudo apt-get install -y build-essential pkg-config libcairo2-dev ffmpeg fonts-inter
```

`fonts-inter` is optional; without it the captions fall back to another sans font.

## 2. Render

```
cd worlds/world001
./render.sh SEED HOURS [TICKS_PER_FRAME] [WIDTH HEIGHT]
```

The release render of World 001 is:

```
./render.sh 1 8
```

It writes, in `worlds/world001/`:

- `world001_seed1_8h.mp4`: the video, 1920×1080, 30 fps, H.264
- `chapters.txt`: paste into the YouTube description as chapter markers
- `events.txt`: every caption, with video time and world time

A quick sped-up preview (about 3 minutes, 720p, 20 simulated minutes per frame):

```
./render.sh 1 0.05 20 1280 720
```

## 3. What to expect

- An 8-hour video is 864,000 frames. On a 2-core machine the preview ran at about
  80 frames a second, so allow **3 to 5 hours** for the full render.
- Expect a file of roughly **4 to 6 GB**.
- Sound is made by a second copy of the simulation running alongside (same seed, same world),
  streamed to ffmpeg through a named pipe. Both copies must finish; `render.sh` waits for them.
- Expect both CPU cores to be busy for the whole render.

## 4. Keeping a long render alive

Run it detached and log progress, so the render outlives the shell that started it:

```
cd worlds/world001
nohup ./render.sh 1 8 > render.log 2>&1 &
tail -f render.log      # ffmpeg prints frame count and speed
```

It is finished when `render.log` ends with `wrote world001_seed1_8h.mp4`.
To check the result: `ffprobe -v error -show_entries format=duration -of csv=p=0 world001_seed1_8h.mp4`
should print about `28800`.

## 5. Getting the file down

A full render is several gigabytes, too big to download in one go. Cut it into pieces:

```
./package.sh worlds/world002/world002_seed3_8h.mp4
```

That makes a `world002_seed3_8h_pieces` folder with pieces of up to 1.9 GB, a SHA-256
checksum, and two join scripts. Hand over everything in that folder. On Windows, put all
the files in one folder and double-click `join.bat`: it rebuilds the video and prints its
checksum to compare. On Mac or Linux, run `./join.sh`. Give a smaller size if needed,
such as `./package.sh FILE 900M`.

Also hand over `chapters.txt` from the world's folder.
