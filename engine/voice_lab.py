"""Try the DJ voice. Edit voice.json in the data folder, then run:

    python voice_lab.py "That one left the room feeling a little warmer. Coming up next, Song, by Band."

It writes voice_lab.wav in the data folder and plays it. With no text it uses a sample line."""
import os
import sys
import winsound

import tts

SAMPLE = "That was a burst of sunshine in the middle of the night. Coming up next, Euratcha, by CSR. Sometimes the quietest moments are the loudest."


def main(argv):
    folder = os.environ.get('MIDNIGHT_DIR') or os.path.join(os.environ.get('APPDATA', '.'), 'Midnight')
    out = os.path.join(folder, 'voice_lab.wav')
    text = ' '.join(argv).strip() or SAMPLE
    if not tts.synthesize_local(text, out):
        print('The local voice is still loading or off. Wait a minute and run this again.')
        return 1
    print('Saved', out)
    winsound.PlaySound(out, winsound.SND_FILENAME)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
