.SUFFIXES:
.DELETE_ON_ERROR:

IMAGE := JoshOS-0.1-x86_64
FAULT_IMAGE := JoshOS-fault-test-x86_64
DOUBLE_FAULT_IMAGE := JoshOS-double-fault-test-x86_64
DIVIDE_FAULT_IMAGE := JoshOS-divide-fault-test-x86_64
PAGE_FAULT_IMAGE := JoshOS-page-fault-test-x86_64
GP_FAULT_IMAGE := JoshOS-gp-fault-test-x86_64
RING3_IMAGE := JoshOS-ring3-test-x86_64
RING3_INPUT_IMAGE := JoshOS-ring3-input-test-x86_64
NATIVE_SESSION_IMAGE := JoshOS-native-session-x86_64
NATIVE_DESKTOP_IMAGE := JoshOS-native-desktop-x86_64
POWEROFF_IMAGE := JoshOS-poweroff-test-x86_64
REBOOT_IMAGE := JoshOS-reboot-test-x86_64
STORAGE_TEST_IMAGE := JoshOS-storage-test-x86_64
STORAGE_TEST_DISK := storage-test.img
NET_TEST_IMAGE := JoshOS-network-test-x86_64
PERSISTENCE_TEST_IMAGE := JoshOS-persistence-test-x86_64
PERSISTENCE_TEST_DISK := persistence-test.img
LIMINE_VERSION := 12.9.0
LIMINE_SHA256 := 84059c93b4ea03994af6d614654c7095291388850ea7b258d64f9263abde5557
LIMINE_URL := https://github.com/Limine-Bootloader/Limine/releases/download/v$(LIMINE_VERSION)/limine-binary.tar.gz

.PHONY: all kernel host-tests run smoke storage-smoke network-smoke persistence-smoke keyboard-smoke input-smoke fault-smoke ring3-smoke ring3-input-smoke power-smoke clean distclean
all: $(IMAGE).iso

limine-binary.tar.gz:
	curl -fL -o $@ $(LIMINE_URL)
	echo "$(LIMINE_SHA256)  $@" | sha256sum -c -

limine-binary/limine: limine-binary.tar.gz
	rm -rf limine-binary
	gzip -dc limine-binary.tar.gz | tar -xf -
	$(MAKE) -C limine-binary

kernel/.deps-obtained:
	sh kernel/get-deps

kernel: kernel/.deps-obtained
	$(MAKE) -C kernel EXTRA_CPPFLAGS="$(EXTRA_CPPFLAGS)"

host-tests:
	$(MAKE) -C kernel host-tests

$(IMAGE).iso: limine-binary/limine kernel limine.conf
	rm -rf iso_root
	mkdir -p iso_root/boot/limine iso_root/EFI/BOOT
	cp kernel/bin/kernel iso_root/boot/kernel
	cp limine.conf iso_root/boot/limine/limine.conf
	cp limine-binary/limine-bios.sys limine-binary/limine-bios-cd.bin iso_root/boot/limine/
	cp limine-binary/limine-uefi-cd.bin iso_root/boot/limine/
	cp limine-binary/BOOTX64.EFI limine-binary/BOOTIA32.EFI iso_root/EFI/BOOT/
	xorriso -as mkisofs -R -r -J \
		-b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
		-hfsplus -apm-block-size 2048 \
		--efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		iso_root -o $@
	./limine-binary/limine bios-install $@
	rm -rf iso_root

run: $(IMAGE).iso
	qemu-system-x86_64 -M q35 -m 512M -cdrom $(IMAGE).iso -nic user,model=e1000

smoke: $(IMAGE).iso
	rm -f boot.log
	-timeout 10s qemu-system-x86_64 -M q35 -smp 4 -m 256M -cdrom $(IMAGE).iso -nic user,model=e1000 -display none -serial stdio -no-reboot > boot.log 2>&1
	grep -q JOSHOS_CPU_FEATURES_OK boot.log
	grep -q JOSHOS_NX_OK boot.log
	grep -q JOSHOS_GDT_TSS_OK boot.log
	grep -q JOSHOS_IDT_OK boot.log
	grep -q JOSHOS_PMM_OK boot.log
	grep -q JOSHOS_PMM_STRESS_OK boot.log
	grep -q JOSHOS_PAGING_TABLES_OK boot.log
	grep -q JOSHOS_PAGING_OWNED_OK boot.log
	grep -q JOSHOS_PAGING_PERMISSIONS_OK boot.log
	grep -q JOSHOS_ADDRESS_SPACE_LIFECYCLE_OK boot.log
	grep -q JOSHOS_SCHEDULER_OK boot.log
	grep -q JOSHOS_PROCESS_CR3_SWITCH_OK boot.log
	grep -q JOSHOS_PROCESS_RSP0_SWITCH_OK boot.log
	grep -q JOSHOS_PROCESS_LIFECYCLE_OK boot.log
	grep -q JOSHOS_PROCESS_OBJECT_OK boot.log
	grep -q JOSHOS_PROCESS_EXIT_OK boot.log
	grep -q JOSHOS_PROCESS_EXIT_TO_SCHEDULER_OK boot.log
	grep -q JOSHOS_PROCESS_WAIT_REAP_OK boot.log
	grep -q JOSHOS_PROCESS_FAULT_OK boot.log
	grep -q JOSHOS_PROCESS_CPL3_FAULT_OK boot.log
	grep -q JOSHOS_PROCESS_LIFECYCLE_SELFTEST_OK boot.log
	grep -q JOSHOS_SCHEDULER_BLOCK_WAKE_OK boot.log
	grep -q JOSHOS_TWO_USER_TASKS_ISOLATED_OK boot.log
	grep -q JOSHOS_USER_TIMER_PREEMPT_PEER_OK boot.log
	grep -q JOSHOS_BSP_USER_PREEMPT_OK boot.log
	grep -q JOSHOS_ELF_ROLLBACK_OK boot.log
	grep -q JOSHOS_OWNED_ELF_MULTISEGMENT_OK boot.log
	grep -q JOSHOS_PROCESS_AUTHORITY_OK boot.log
	grep -q JOSHOS_HEAP_OK boot.log
	grep -q JOSHOS_HEAP_SELF_TEST_OK boot.log
	grep -q JOSHOS_PCI_OK boot.log
	grep -q JOSHOS_E1000_OK boot.log
	grep -q JOSHOS_NET_LOOPBACK_OK boot.log
	grep -q JOSHOS_STORAGE_SERVICES_OK boot.log
	grep -q JOSHOS_STORAGE_RUNTIME_OK boot.log
	grep -q JOSHOS_ACPI_MADT_OK boot.log
	grep -q JOSHOS_APIC_OK boot.log
	grep -q JOSHOS_IOAPIC_OK boot.log
	grep -q JOSHOS_SMP_TOPOLOGY_OK boot.log
	grep -q JOSHOS_PERCPU_STACKS_OK boot.log
	grep -q JOSHOS_SMP_MULTICPU_OK boot.log
	grep -q JOSHOS_TIMER_CONFIG_OK boot.log
	grep -q JOSHOS_KEYBOARD_IRQ_CONFIG_OK boot.log
	grep -q JOSHOS_TIMER_IRQ_OK boot.log
	grep -q JOSHOS_IPI_OK boot.log
	grep -q JOSHOS_SMP_AP_STARTUP_OK boot.log
	grep -q JOSHOS_SMP_CROSS_CPU_IPI_OK boot.log
	grep -q JOSHOS_SMP_ALLOCATOR_SCHEDULER_OK boot.log
	grep -q JOSHOS_SMP_INDEPENDENT_WORK_OK boot.log
	grep -q 'JOSHOS_SMP_ONLINE_COUNT=0x0000000000000004' boot.log
	grep -q JOSHOS_INTERRUPT_INPUT_READY boot.log
	grep -q JOSHOS_BOOT_OK boot.log
	grep -q JOSHOS_PCI_USER_AUTHORITY_OK boot.log
	python3 kernel/tests/qemu_pci_matrix.py $(IMAGE).iso boot.log
	@echo "Josh OS boot smoke test passed."

storage-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	python3 kernel/tests/make_storage_image.py $(STORAGE_TEST_DISK)
	$(MAKE) IMAGE=$(STORAGE_TEST_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_STORAGE_TEST $(STORAGE_TEST_IMAGE).iso
	rm -f storage-boot.log
	-timeout 15s qemu-system-x86_64 -M q35 -smp 2 -m 256M -cdrom $(STORAGE_TEST_IMAGE).iso \
		-boot order=d \
		-nic user,model=e1000 \
		-device ich9-ahci,id=storage_ahci \
		-drive file=$(STORAGE_TEST_DISK),if=none,id=storage_disk,format=raw \
		-device ide-hd,drive=storage_disk,bus=storage_ahci.0 \
		-display none -serial stdio -no-reboot > storage-boot.log 2>&1
	cat storage-boot.log
	grep -q JOSHOS_PCI_OK storage-boot.log
	grep -q JOSHOS_AHCI_OK storage-boot.log
	grep -q JOSHOS_STORAGE_PARTITION_OK storage-boot.log
	grep -q JOSHOS_STORAGE_READ_OK storage-boot.log
	grep -q JOSHOS_STORAGE_FLUSH_OK storage-boot.log
	grep -q JOSHOS_STORAGE_WRITE_OK storage-boot.log
	grep -q JOSHOS_STORAGE_TEST_OK storage-boot.log
	grep -q JOSHOS_BOOT_OK storage-boot.log
	@echo "Josh OS AHCI storage smoke test passed."
	$(MAKE) -C kernel clean
	rm -f storage-boot.log $(STORAGE_TEST_IMAGE).iso $(STORAGE_TEST_DISK)

network-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(NET_TEST_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_NET_TEST $(NET_TEST_IMAGE).iso
	rm -f net-boot.log
	-timeout 15s qemu-system-x86_64 -M q35 -smp 2 -m 256M -cdrom $(NET_TEST_IMAGE).iso \
		-nic user,model=e1000 -display none -serial stdio -no-reboot > net-boot.log 2>&1
	cat net-boot.log
	grep -q JOSHOS_E1000_OK net-boot.log
	grep -q JOSHOS_NET_INTERFACE_OK net-boot.log
	grep -q JOSHOS_NET_ARP_OK net-boot.log
	grep -q JOSHOS_NET_ICMP_OK net-boot.log
	grep -q JOSHOS_BOOT_OK net-boot.log
	@echo "Josh OS ARP/ICMP network smoke test passed."
	$(MAKE) -C kernel clean
	rm -f net-boot.log $(NET_TEST_IMAGE).iso

persistence-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	python3 kernel/tests/make_storage_image.py $(PERSISTENCE_TEST_DISK)
	$(MAKE) IMAGE=$(PERSISTENCE_TEST_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_PERSISTENCE_TEST $(PERSISTENCE_TEST_IMAGE).iso
	rm -f persistence-boot.log
	python3 kernel/tests/qemu_persistence_smoke.py $(PERSISTENCE_TEST_IMAGE).iso $(PERSISTENCE_TEST_DISK)
	@echo "Josh OS two-boot persistent storage smoke test passed."
	$(MAKE) -C kernel clean
	rm -f persistence-boot.log $(PERSISTENCE_TEST_IMAGE).iso $(PERSISTENCE_TEST_DISK)

keyboard-smoke: $(IMAGE).iso
	python3 kernel/tests/qemu_keyboard_smoke.py $(IMAGE).iso

input-smoke: $(IMAGE).iso
	python3 kernel/tests/qemu_input_smoke.py $(IMAGE).iso

.PHONY: native-session-smoke
native-session-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(NATIVE_SESSION_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_NATIVE_SESSION $(NATIVE_SESSION_IMAGE).iso
	python3 kernel/tests/qemu_native_session_smoke.py $(NATIVE_SESSION_IMAGE).iso
	$(MAKE) -C kernel clean

.PHONY: native-desktop-smoke
native-desktop-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(NATIVE_DESKTOP_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_NATIVE_DESKTOP $(NATIVE_DESKTOP_IMAGE).iso
	python3 kernel/tests/qemu_native_desktop_smoke.py $(NATIVE_DESKTOP_IMAGE).iso
	$(MAKE) -C kernel clean

fault-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	@set -e; mkdir -p panic-evidence; \
	  for kind in ud2 divide page gp double_fault early; do \
	    macro=$$(printf '%s' "$$kind" | tr '[:lower:]' '[:upper:]'); \
	    image="JoshOS-panic-$$kind"; \
	    $(MAKE) -C kernel clean; \
	    $(MAKE) IMAGE="$$image" EXTRA_CPPFLAGS="-DJOSHOS_FAULT_TEST_$$macro" "$$image.iso"; \
	    sha256sum "$$image.iso" kernel/bin/kernel > "panic-evidence/$$kind.sha256"; \
	    nm -n kernel/bin/kernel > "panic-evidence/$$kind.symbols"; \
	    python3 kernel/tests/qemu_panic_smoke.py "$$image.iso" "$$kind"; \
	    rm -f "$$image.iso"; \
	  done
	$(MAKE) -C kernel clean

ring3-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(RING3_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_RING3_TEST $(RING3_IMAGE).iso
	rm -f ring3-boot.log
	-timeout 10s qemu-system-x86_64 -M q35 -m 256M -cdrom $(RING3_IMAGE).iso -display none -serial stdio -no-reboot > ring3-boot.log 2>&1
	cat ring3-boot.log
	grep -q JOSHOS_SCHEDULER_OK ring3-boot.log
	grep -q JOSHOS_ADDRESS_SPACE_LIFECYCLE_OK ring3-boot.log
	grep -q JOSHOS_GUARDED_USER_KERNEL_STACK_OK ring3-boot.log
	grep -q JOSHOS_USER_ELF_LOADED ring3-boot.log
	grep -q JOSHOS_USER_PAGING_OK ring3-boot.log
	grep -q JOSHOS_RING3_ENTER ring3-boot.log
	grep -q JOSHOS_RING3_SYSCALL_OK ring3-boot.log
	grep -q JOSHOS_USERSPACE_HELLO ring3-boot.log
	grep -q JOSHOS_USER_COPY_NEGATIVE_OK ring3-boot.log
	grep -q 'JOSHOS_USERSPACE_EXIT_STATUS=0x0000000000000000' ring3-boot.log
	grep -q JOSHOS_USERSPACE_EXIT_OK ring3-boot.log
	@echo "Josh OS Ring 3 syscall smoke test passed."
	$(MAKE) -C kernel clean
	rm -f ring3-boot.log $(RING3_IMAGE).iso

ring3-input-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(RING3_INPUT_IMAGE) EXTRA_CPPFLAGS="-DJOSHOS_RING3_TEST -DJOSHOS_RING3_INPUT_TEST" $(RING3_INPUT_IMAGE).iso
	rm -f ring3-input-boot.log
	-timeout 10s qemu-system-x86_64 -M q35 -m 256M -cdrom $(RING3_INPUT_IMAGE).iso -display none -serial stdio -no-reboot > ring3-input-boot.log 2>&1
	cat ring3-input-boot.log
	grep -q JOSHOS_SCHEDULER_OK ring3-input-boot.log
	grep -q JOSHOS_ADDRESS_SPACE_LIFECYCLE_OK ring3-input-boot.log
	grep -q JOSHOS_GUARDED_USER_KERNEL_STACK_OK ring3-input-boot.log
	grep -q JOSHOS_USER_ELF_LOADED ring3-input-boot.log
	grep -q JOSHOS_USER_PAGING_OK ring3-input-boot.log
	grep -q JOSHOS_RING3_ENTER ring3-input-boot.log
	grep -q JOSHOS_RING3_SYSCALL_OK ring3-input-boot.log
	grep -q JOSHOS_USERSPACE_HELLO ring3-input-boot.log
	grep -q JOSHOS_USERSPACE_INPUT_OK ring3-input-boot.log
	grep -q 'JOSHOS_USERSPACE_EXIT_STATUS=0x0000000000000000' ring3-input-boot.log
	grep -q JOSHOS_USERSPACE_EXIT_OK ring3-input-boot.log
	@echo "Josh OS Ring 3 input API smoke test passed."
	$(MAKE) -C kernel clean
	rm -f $(RING3_INPUT_IMAGE).iso

power-smoke: limine-binary/limine kernel/.deps-obtained limine.conf
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(POWEROFF_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_POWER_TEST_POWEROFF $(POWEROFF_IMAGE).iso
	python3 kernel/tests/qemu_power_smoke.py poweroff $(POWEROFF_IMAGE).iso
	rm -f $(POWEROFF_IMAGE).iso
	$(MAKE) -C kernel clean
	$(MAKE) IMAGE=$(REBOOT_IMAGE) EXTRA_CPPFLAGS=-DJOSHOS_POWER_TEST_REBOOT $(REBOOT_IMAGE).iso
	python3 kernel/tests/qemu_power_smoke.py reboot $(REBOOT_IMAGE).iso
	rm -f $(REBOOT_IMAGE).iso
	$(MAKE) -C kernel clean
	@echo "Josh OS ACPI power management smoke tests passed."

clean:
	$(MAKE) -C kernel clean
	rm -rf iso_root boot.log storage-boot.log persistence-boot.log net-boot.log $(STORAGE_TEST_DISK) $(PERSISTENCE_TEST_DISK) keyboard-smoke.log keyboard-smoke.monitor input-smoke.log input-smoke.monitor fault-boot.log divide-fault-boot.log page-fault-boot.log gp-fault-boot.log double-fault-boot.log ring3-boot.log ring3-input-boot.log power-smoke-*.log $(IMAGE).iso $(STORAGE_TEST_IMAGE).iso $(NET_TEST_IMAGE).iso $(PERSISTENCE_TEST_IMAGE).iso $(FAULT_IMAGE).iso $(DIVIDE_FAULT_IMAGE).iso $(PAGE_FAULT_IMAGE).iso $(GP_FAULT_IMAGE).iso $(DOUBLE_FAULT_IMAGE).iso $(RING3_IMAGE).iso $(RING3_INPUT_IMAGE).iso $(POWEROFF_IMAGE).iso $(REBOOT_IMAGE).iso

distclean:
	$(MAKE) -C kernel distclean
	rm -rf iso_root boot.log storage-boot.log persistence-boot.log net-boot.log $(STORAGE_TEST_DISK) $(PERSISTENCE_TEST_DISK) input-smoke.log input-smoke.monitor fault-boot.log divide-fault-boot.log page-fault-boot.log gp-fault-boot.log double-fault-boot.log ring3-boot.log ring3-input-boot.log power-smoke-*.log $(IMAGE).iso $(STORAGE_TEST_IMAGE).iso $(NET_TEST_IMAGE).iso $(PERSISTENCE_TEST_IMAGE).iso $(FAULT_IMAGE).iso $(DIVIDE_FAULT_IMAGE).iso $(PAGE_FAULT_IMAGE).iso $(GP_FAULT_IMAGE).iso $(DOUBLE_FAULT_IMAGE).iso limine-binary limine-binary.tar.gz
