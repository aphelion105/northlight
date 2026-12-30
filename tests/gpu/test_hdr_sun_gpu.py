# northlight-test: requires=windows-gpu,zig,client,d3d9
"""Production hdr_sun_glare_gpu.cpp: daylight headroom, moon, clouds and occlusion."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_hdr_sun_gpu import main

if __name__ == '__main__':
    main()
