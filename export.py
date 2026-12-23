import shutil
import subprocess
from pathlib import Path

out_dir = Path("EXPORT/packaged")
if out_dir.exists():
    shutil.rmtree(out_dir)
out_dir.mkdir(parents=True, exist_ok=True)

image_tag = "openplayer-builder"
container_name = "openplayer-export"

subprocess.run(["docker", "build", "--network=host", "-t", image_tag, "."], check=True)
subprocess.run(["docker", "create", "--name", container_name, image_tag], check=True)

try:
    subprocess.run(["docker", "cp", f"{container_name}:/app/EXPORT/packaged/.", str(out_dir)], check=True)
finally:
    subprocess.run(["docker", "rm", "-f", container_name], check=False)
