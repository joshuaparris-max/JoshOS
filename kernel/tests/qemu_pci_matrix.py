"""Exercise native discovery, claims and Ring 3 inventory on QEMU chipsets."""
import pathlib
import re
import subprocess
import sys

RECORD = re.compile(r"^JOSHOS_PCI_RECORD=(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+),(0x[0-9a-fA-F]+)$", re.M)

def verify(name, log, ahci, e1000, virtio=False):
    records = [tuple(int(x, 16) for x in m.groups()) for m in RECORD.finditer(log)]
    assert "JOSHOS_PCI_USER_AUTHORITY_OK" in log, name
    assert "JOSHOS_PCI_INVENTORY_OK" in log, name
    assert records and len({r[0] for r in records}) == len(records), name
    ahci_records = [r for r in records if r[2] == 0x010601]
    nic_records = [r for r in records if r[1] == 0x8086100e]
    assert bool(ahci_records) == ahci, (name, ahci_records)
    assert bool(nic_records) == e1000, (name, nic_records)
    for r in records:
        _, _, _, match, owner, size = r
        assert owner == match, (name, r)
        assert (size > 0) == bool(owner), (name, r)
        if owner:
            assert size & (size - 1) == 0, (name, r)
    for r in ahci_records:
        assert r[3] == 2 and r[5] >= 0x100, (name, r)
    for r in nic_records:
        assert r[3] == 1 and r[5] >= 0x20000, (name, r)
    if virtio:
        assert any(r[1] >> 16 == 0x1af4 and r[2] >> 16 == 2
                   and r[3:] == (0, 0, 0) for r in records), name
    expected = "JOSHOS_E1000_OK" if e1000 else "JOSHOS_E1000_ABSENT"
    assert expected in log, (name, expected)
    print(f"{name}: {len(records)} unique PCI functions, resource/owner/ABI checks passed")

def boot(iso, name, machine, extra):
    path = pathlib.Path("pci-matrix-" + name + ".log")
    with path.open("wb") as out:
        try:
            subprocess.run(["qemu-system-x86_64", "-M", machine, "-smp", "4",
                            "-m", "256M", "-cdrom", iso, "-display", "none",
                            "-serial", "stdio", "-no-reboot", *extra],
                           stdout=out, stderr=subprocess.STDOUT, timeout=15,
                           check=True)
        except subprocess.TimeoutExpired:
            pass
    return path.read_text(errors="replace")

if __name__ == "__main__":
    iso, baseline = sys.argv[1:]
    verify("q35-e1000", pathlib.Path(baseline).read_text(errors="replace"), True, True)
    verify("q35-virtio", boot(iso, "q35-virtio", "q35",
            ["-nic", "user,model=virtio-net-pci"]), True, False, True)
    verify("i440fx-no-nic", boot(iso, "i440fx-no-nic", "pc",
            ["-nic", "none"]), False, False)
