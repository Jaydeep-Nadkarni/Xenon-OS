import sys
sys.path.insert(0, "scripts")
from xenon_qemu import QemuVM

iso = sys.argv[1]
cmds = sys.argv[2:]
with QemuVM(iso, accel="kvm") as vm:
    vm.start()
    vm.wait_for(r"xenon> $", timeout=30)
    for c in cmds:
        print("=====", c, flush=True)
        if c.startswith("fault"):
            start = vm.mark()
            vm.send(c + "\r")
            try:
                vm.wait_for(r"System halted\.", timeout=15, since=start)
            except Exception as e:
                print("EXCEPTION", e)
            print(vm.output()[start:], flush=True)
            break
        print(vm.command(c, timeout=60), flush=True)
