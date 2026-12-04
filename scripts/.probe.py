import sys
sys.path.insert(0, "scripts")
from xenon_qemu import QemuVM

iso = sys.argv[1]
cmds = sys.argv[2:]
with QemuVM(iso, accel="kvm") as vm:
    vm.start()
    vm.wait_for(r"xenon> $", timeout=30)
    for c in cmds:
        print("=====", c)
        try:
            print(vm.command(c, timeout=60))
        except Exception as e:  # show what we have on timeout/panic
            print("EXCEPTION", e)
            print(vm.output()[-3000:])
            break
