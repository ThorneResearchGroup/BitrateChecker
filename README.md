Its a pure C program that checks the bit-rate of audio files and ensures that the bitrate in the container matches the actual bitrate


Options:
  -b          Run in benchmark mode
  -f          Enable fast mode
  -a          Enable approximate CBR mode
  --fake-only Only output JSON for files detected as fakes (actual < alleged * 0.9)
  --delete-fakes Delete files detected as fakes
  -q          Suppress output
  -h          Show this help message
