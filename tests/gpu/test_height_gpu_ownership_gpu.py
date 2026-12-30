# northlight-test: requires=windows-gpu,zig,client,d3d9 shared-build=height_ownership_build.py
"""Real D3D9 height upload, pixel and Reset contract."""
import os,subprocess,sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
sys.path.insert(0,os.path.dirname(sys.path[0]))
import northlight_paths as fp
subprocess.run([sys.executable,fp.TESTS/'test_height_gpu_ownership.py','--backend',os.environ.get('NORTHLIGHT_TEST_D3D9',fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll')],check=True)
