import subprocess
import sys

def run_cmd(index):
    with subprocess.Popen(
            cmds[index],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            bufsize=1,
            shell=True
    ) as process:
        for line in process.stdout:
            print(line, end="", flush=True)

cmds = [
    "xmake f -p linux -a x86_64 -m debug -c -y && xmake -v",
    "xmake f -p linux -a x86_64 -m release -c -y && xmake clean && xmake -r -v",
    "xmake f -p mingw -a x86_64 -m release -c -y && xmake clean && xmake -r -v",
    "xmake f -p mingw -a i386 -m release -c -y && xmake clean && xmake -r -v"
]

platform = sys.argv[1]

if platform == "all":
    for i in range(4):
        run_cmd(i)
else:
    if platform == "linux":
        mode = sys.argv[2]
    else:
        arch = sys.argv[2]

    if platform == "linux":
        if mode == "debug":
            run_cmd(0)
        else:
            run_cmd(1)
    if platform == "windows" and arch == "x64":
        run_cmd(2)
    elif platform == "windows" and arch == "x86":
        run_cmd(3)
