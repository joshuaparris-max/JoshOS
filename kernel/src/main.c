#include "build_identity.h"
#include <stdint.h>
#include "timer.h"
#include "userspace.h"
#include "input.h"
#include "input_repeat.h"
#include "apic.h"
#include "acpi.h"
#include "boot.h"
#include "cpu.h"
#include "desktop.h"
#include "e1000.h"
#include "gdt.h"
#include "gfx.h"
#include "heap.h"
#include "interrupts.h"
#include "keyboard.h"
#include "mouse.h"
#include "net.h"
#include "net_stack.h"
#include "pmm.h"
#include "paging.h"
#include "panic.h"
#include "pci.h"
#include "process.h"
#include "power.h"
#include "serial.h"
#include "scheduler.h"
#include "shell.h"
#include "smp.h"
#include "storage_runtime.h"
#include "native_session.h"

static boot_context_t boot_context;
static cpu_features_t cpu_features;
static acpi_platform_info_t platform_info;


#ifdef JOSHOS_RING3_INPUT_TEST
static void seed_ring3_input_events(void) {
    input_reset();
    for (uint32_t i = 0; i < INPUT_QUEUE_MAX_EVENTS + 2u; ++i) {
        input_event_t event = {0};
        if (i == 0) {
            event.type = INPUT_EVENT_KEY;
            event.code = 0x1eu;
            event.pressed = 1;
            event.character = 'x';
        } else if (i == 1) {
            event.type = INPUT_EVENT_POINTER;
            event.code = INPUT_POINTER_MOVE;
            event.value_x = 7;
            event.value_y = -3;
            event.buttons = INPUT_BUTTON_LEFT;
        } else {
            event.type = INPUT_EVENT_KEY;
            event.code = (uint16_t)i;
            event.pressed = 1;
        }
        (void)input_push_isr(&event);
    }
}
#endif

static void halt_forever(void) {
    for (;;) __asm__ volatile ("hlt");
}

#if defined(JOSHOS_FAULT_TEST_UD2) || defined(JOSHOS_FAULT_TEST_DIVIDE) || defined(JOSHOS_FAULT_TEST_PAGE) || defined(JOSHOS_FAULT_TEST_GP) || defined(JOSHOS_FAULT_TEST_DOUBLE_FAULT)
static __attribute__((noinline)) void deliberate_fault(void) {
#ifdef JOSHOS_FAULT_TEST_UD2
    serial_write("JOSHOS_FAULT_TEST_UD2\n");
    __asm__ volatile (
        "mov %%rsp, %%r14\n\t"
        "movabs $0x1122334455667788, %%rax\n\t"
        "movabs $0x8877665544332211, %%r15\n\t"
        "ud2"
        :
        :
        : "rax", "r14", "r15", "memory"
    );
    halt_forever();
#endif

#ifdef JOSHOS_FAULT_TEST_DIVIDE
    serial_write("JOSHOS_FAULT_TEST_DIVIDE\n");
    __asm__ volatile (
        "mov $1, %%eax\n\t"
        "xor %%edx, %%edx\n\t"
        "xor %%ecx, %%ecx\n\t"
        "div %%ecx"
        :
        :
        : "rax", "rcx", "rdx", "memory"
    );
    serial_write("JOSHOS_ERROR_DIVIDE_TEST_RETURNED\n");
    halt_forever();
#endif

#ifdef JOSHOS_FAULT_TEST_PAGE
    serial_write("JOSHOS_FAULT_TEST_PAGE\n");
    __asm__ volatile (
        "movabs $0x00007ffffffff000, %%rax\n\t"
        "movq $0x1, (%%rax)"
        :
        :
        : "rax", "memory"
    );
    serial_write("JOSHOS_ERROR_PAGE_TEST_RETURNED\n");
    halt_forever();
#endif

#ifdef JOSHOS_FAULT_TEST_GP
    serial_write("JOSHOS_FAULT_TEST_GP\n");
    __asm__ volatile (
        "movw $0xffff, %%ax\n\t"
        "movw %%ax, %%ds"
        :
        :
        : "rax", "memory"
    );
    serial_write("JOSHOS_ERROR_GP_TEST_RETURNED\n");
    halt_forever();
#endif

#ifdef JOSHOS_FAULT_TEST_DOUBLE_FAULT
    serial_write("JOSHOS_FAULT_TEST_DOUBLE_FAULT\n");
    interrupts_arm_double_fault_test();
    __asm__ volatile (
        "movw $0xffff, %%ax\n\t"
        "movw %%ax, %%ds"
        :
        :
        : "rax", "memory"
    );
    serial_write("JOSHOS_ERROR_DOUBLE_FAULT_TEST_RETURNED\n");
    halt_forever();
#endif

}

static __attribute__((noinline)) void fault_test_caller(void) {
    deliberate_fault();
    __asm__ volatile ("" ::: "memory");
}
#endif

#ifdef JOSHOS_NET_TEST
static const uint8_t net_test_ip[4] = {10, 0, 2, 15};
static const uint8_t net_test_netmask[4] = {255, 255, 255, 0};
static const uint8_t net_test_gateway[4] = {10, 0, 2, 2};

static int net_wait_for_arp(const uint8_t ip[4],
                            uint8_t mac[6],
                            uint64_t timeout_ms) {
    uint64_t start = timer_now_ns();
    uint64_t timeout = timeout_ms * UINT64_C(1000000);
    for (;;) {
        e1000_poll();
        net_stack_status_t status = net_stack_arp_lookup(ip, mac);
        if (status == NET_STACK_OK) return 1;
        if (status != NET_STACK_ARP_PENDING &&
            status != NET_STACK_NOT_FOUND) {
            return 0;
        }
        if (timer_now_ns() - start >= timeout) return 0;
        if (!timer_sleep_ms(1)) return 0;
    }
}

static int net_wait_for_icmp_reply(uint64_t timeout_ms) {
    uint64_t start = timer_now_ns();
    uint64_t timeout = timeout_ms * UINT64_C(1000000);
    for (;;) {
        e1000_poll();
        if (net_stack_icmp_reply_received()) return 1;
        if (timer_now_ns() - start >= timeout) return 0;
        if (!timer_sleep_ms(1)) return 0;
    }
}

static void net_live_arp_icmp_test(void) {
    uint8_t gateway_mac[6];

    if (net_stack_arp_request(net_test_gateway) != NET_STACK_OK) {
        serial_write("JOSHOS_ERROR_NET_ARP_REQUEST\n");
        return;
    }
    if (!net_wait_for_arp(net_test_gateway, gateway_mac, 1000u)) {
        serial_write("JOSHOS_ERROR_NET_ARP_TIMEOUT\n");
        return;
    }
    serial_write("JOSHOS_NET_ARP_OK\n");

    if (net_stack_icmp_echo(
            net_test_gateway, 0x4a53u, 1u, "josh", 4u) != NET_STACK_OK) {
        serial_write("JOSHOS_ERROR_NET_ICMP_SEND\n");
        return;
    }
    if (!net_wait_for_icmp_reply(1000u)) {
        serial_write("JOSHOS_ERROR_NET_ICMP_TIMEOUT\n");
        return;
    }
    serial_write("JOSHOS_NET_ICMP_OK\n");
}
#endif

static __attribute__((noreturn)) void kernel_after_paging(void) {
    if ((cpu_read_cr3() & UINT64_C(0x000ffffffffff000)) !=
        paging_current_root()) {
        serial_write("JOSHOS_ERROR_PAGING_CR3\n");
        halt_forever();
    }
    serial_write("JOSHOS_PAGING_OWNED_OK\n");

    if (!paging_verify_kernel_layout()) {
        serial_write("JOSHOS_ERROR_PAGING_PERMISSIONS\n");
        halt_forever();
    }
    serial_write("JOSHOS_PAGING_PERMISSIONS_OK\n");
    if (!gdt_guard_exception_stack() || !paging_address_space_self_test()) {
        serial_write("JOSHOS_ERROR_VM_LIFECYCLE\n");
        halt_forever();
    }
    serial_write("JOSHOS_ADDRESS_SPACE_LIFECYCLE_OK\n");
    panic_prepare(&boot_context);

#if defined(JOSHOS_FAULT_TEST_UD2) || defined(JOSHOS_FAULT_TEST_DIVIDE) || defined(JOSHOS_FAULT_TEST_PAGE) || defined(JOSHOS_FAULT_TEST_GP) || defined(JOSHOS_FAULT_TEST_DOUBLE_FAULT)
    fault_test_caller();
#endif

    scheduler_init();
    if (!scheduler_self_test()) {
        serial_write("JOSHOS_ERROR_SCHEDULER_TEST\n");
        halt_forever();
    }
    serial_write("JOSHOS_SCHEDULER_OK\n");

    process_init();
    if (!process_self_test()) {
        serial_write("JOSHOS_ERROR_PROCESS_OBJECT_TEST\n");
        halt_forever();
    }
    if (!process_lifecycle_self_test()) {
        serial_write("JOSHOS_ERROR_PROCESS_LIFECYCLE_TEST\n");
        halt_forever();
    }
    pci_init();
    if (pci_device_count() == 0 || pci_inventory_truncated()) {
        serial_write("JOSHOS_ERROR_PCI_ENUMERATION\n");
        halt_forever();
    }
    serial_write("JOSHOS_PCI_OK\n");
    if (!process_elf_self_test()) {
        serial_write("JOSHOS_ERROR_PROCESS_ELF_TEST\n");
        halt_forever();
    }

#ifdef JOSHOS_RING3_TEST
#ifdef JOSHOS_RING3_INPUT_TEST
    seed_ring3_input_events();
#endif
    userspace_ring3_self_test();
#endif

    heap_status_t heap_status = heap_kernel_init(&boot_context);
    if (heap_status != HEAP_OK) {
        serial_write("JOSHOS_ERROR_HEAP_INIT\n");
        serial_write(heap_status_string(heap_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_HEAP_OK\n");

    if (!heap_self_test()) {
        serial_write("JOSHOS_ERROR_HEAP_SELF_TEST\n");
        halt_forever();
    }
    serial_write("JOSHOS_HEAP_SELF_TEST_OK\n");

    if (!net_self_test()) {
        serial_write("JOSHOS_ERROR_NET_LOOPBACK\n");
        halt_forever();
    }
    serial_write("JOSHOS_NET_LOOPBACK_OK\n");

    if (!storage_runtime_init(&boot_context)) {
        serial_write("JOSHOS_ERROR_STORAGE_RUNTIME\n");
        halt_forever();
    }
    serial_write("JOSHOS_STORAGE_RUNTIME_OK\n");

    uint32_t net_device_id = 0;
#ifdef JOSHOS_NET_TEST
    int e1000_ready = 0;
#endif
    e1000_status_t e1000_status = e1000_init(&net_device_id);
    if (e1000_status == E1000_OK) {
#ifdef JOSHOS_NET_TEST
        e1000_ready = 1;
#endif
        serial_write("JOSHOS_E1000_OK\n");
#ifdef JOSHOS_NET_TEST
        net_stack_init();
        const uint8_t *net_mac = e1000_mac_address();
        if (!net_mac || net_stack_configure(
                net_device_id, net_mac, net_test_ip,
                net_test_netmask, net_test_gateway) != NET_STACK_OK) {
            serial_write("JOSHOS_ERROR_NET_INTERFACE\n");
        } else {
            serial_write("JOSHOS_NET_INTERFACE_OK\n");
        }
#endif
    } else if (e1000_status == E1000_NOT_FOUND) {
        serial_write("JOSHOS_E1000_ABSENT\n");
    } else {
        serial_write("JOSHOS_ERROR_E1000_INIT\n");
        serial_write(e1000_status_string(e1000_status));
        serial_write("\n");
        halt_forever();
    }

    /* Boot-time audit after the supported drivers have taken ownership. */
    for (uint32_t i = 0; i < pci_device_count(); ++i) {
        pci_inventory_record_t record;
        if (!pci_inventory_read(i, &record)) halt_forever();
        serial_write("JOSHOS_PCI_RECORD=");
        serial_write_hex64(((uint64_t)record.bus << 16) |
                           ((uint64_t)record.device << 8) | record.function);
        serial_write(",");
        serial_write_hex64(((uint64_t)record.vendor_id << 16) | record.device_id);
        serial_write(",");
        serial_write_hex64(((uint64_t)record.class_code << 16) |
                           ((uint64_t)record.subclass << 8) | record.prog_if);
        serial_write(",");
        serial_write_hex64(record.matched_driver);
        serial_write(",");
        serial_write_hex64(record.owner);
        serial_write(",");
        serial_write_hex64(record.claim_size);
        serial_write("\n");
        if (record.owner) {
            for (uint8_t n = 0; n < 6u; ++n) {
                pci_resource_t resource;
                if (!pci_resource_at(pci_device_at(i), n, &resource)) continue;
                if (!pci_resource_contains(&resource, 0, resource.size) ||
                    pci_resource_contains(&resource, resource.size, 1))
                    halt_forever();
                serial_write("JOSHOS_PCI_APERTURE=");
                serial_write_hex64(((uint64_t)record.bus << 16) |
                                   ((uint64_t)record.device << 8) | record.function);
                serial_write(",");
                serial_write_hex64(n);
                serial_write(",");
                serial_write_hex64(resource.is_io);
                serial_write(",");
                serial_write_hex64(resource.size);
                serial_write("\n");
            }
            pci_resource_t unused;
            if (pci_claim_mmio(pci_device_at(i), (pci_driver_t)record.owner,
                               record.claimed_bar, 1, &unused) != PCI_ALREADY_CLAIMED)
                halt_forever();
        }
    }
    serial_write("JOSHOS_PCI_INVENTORY_OK\n");

    acpi_status_t acpi_status =
        acpi_kernel_discover(&boot_context, &platform_info);
    if (acpi_status != ACPI_OK) {
        serial_write("JOSHOS_ERROR_ACPI_MADT\n");
        serial_write(acpi_status_string(acpi_status));
        serial_write("\n");
        halt_forever();
    }
    if (platform_info.cpu_count == 0 ||
        platform_info.ioapic_count == 0) {
        serial_write("JOSHOS_ERROR_ACPI_TOPOLOGY\n");
        halt_forever();
    }
    serial_write("JOSHOS_ACPI_MADT_OK\n");

    power_init(&platform_info);
    if (platform_info.power.found) {
        serial_write("JOSHOS_ACPI_FADT_OK\n");
    }
    if (platform_info.power.s5_valid) {
        serial_write("JOSHOS_ACPI_S5_OK\n");
    }
    if (platform_info.power.reset_supported) {
        serial_write("JOSHOS_ACPI_RESET_OK\n");
    }

    apic_status_t apic_status =
        apic_init(&platform_info, &cpu_features);
    if (apic_status != APIC_OK) {
        serial_write("JOSHOS_ERROR_APIC_INIT\n");
        serial_write(apic_status_string(apic_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_APIC_OK\n");
    serial_write("JOSHOS_IOAPIC_OK\n");

    smp_status_t smp_status =
        smp_init(&platform_info, apic_local_id());
    if (smp_status != SMP_OK) {
        serial_write("JOSHOS_ERROR_SMP_INIT\n");
        serial_write(smp_status_string(smp_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_SMP_TOPOLOGY_OK\n");
    serial_write("JOSHOS_PERCPU_STACKS_OK\n");
    if (smp_cpu_count() > 1) {
        serial_write("JOSHOS_SMP_MULTICPU_OK\n");
    }

    input_reset();

    timer_status_t timer_status = timer_init(100);
    if (timer_status != TIMER_OK) {
        serial_write("JOSHOS_ERROR_TIMER_INIT\n");
        serial_write(timer_status_string(timer_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_TIMER_CONFIG_OK\n");

    keyboard_status_t keyboard_status = keyboard_init();
    if (keyboard_status != KEYBOARD_OK) {
        serial_write("JOSHOS_ERROR_KEYBOARD_INIT\n");
        serial_write(keyboard_status_string(keyboard_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_KEYBOARD_IRQ_CONFIG_OK\n");

    mouse_status_t mouse_status = mouse_init();
    if (mouse_status == MOUSE_OK) {
        serial_write("JOSHOS_MOUSE_IRQ_CONFIG_OK\n");
    } else {
        serial_write("JOSHOS_MOUSE_UNAVAILABLE\n");
        serial_write(mouse_status_string(mouse_status));
        serial_write("\n");
    }

    gfx_init(&boot_context.framebuffer);
    desktop_layout_t layout = desktop_draw();
    shell_init(layout.terminal_x, layout.terminal_y, layout.terminal_w, layout.terminal_h,
               boot_context.usable_memory_mib);

    interrupts_enable();

    uint64_t timer_before = timer_ticks();
    if (!timer_sleep_ms(30)) {
        serial_write("JOSHOS_ERROR_TIMER_SLEEP\n");
        halt_forever();
    }
    uint64_t timer_after = timer_ticks();
    if (timer_after <= timer_before ||
        timer_now_ns() == 0 ||
        timer_frequency_hz() == 0) {
        serial_write("JOSHOS_ERROR_TIMER_IRQ\n");
        halt_forever();
    }
    serial_write("JOSHOS_TIMER_IRQ_OK\n");

    /* Before AP startup: deliberately isolate the first preemptible lane. */
    if (!process_preemption_self_test()) {
        serial_write("JOSHOS_ERROR_BSP_USER_PREEMPT\n");
        halt_forever();
    }

    if (!smp_self_ipi_test()) {
        serial_write("JOSHOS_ERROR_IPI_TEST\n");
        halt_forever();
    }
    serial_write("JOSHOS_IPI_OK\n");
    if (!smp_start_and_test()) {
        serial_write("JOSHOS_ERROR_SMP_RUNTIME\n");
        halt_forever();
    }
    serial_write("JOSHOS_INTERRUPT_INPUT_READY\n");

#ifdef JOSHOS_NET_TEST
    if (e1000_ready) net_live_arp_icmp_test();
#endif

    serial_write("JOSHOS_BOOT_OK\n");

#ifdef JOSHOS_NATIVE_DESKTOP
    if (!native_desktop_run()) {
        serial_write("JOSHOS_ERROR_NATIVE_DESKTOP\n");
        halt_forever();
    }
#elif defined(JOSHOS_NATIVE_SESSION)
    if (!native_session_run()) {
        serial_write("JOSHOS_ERROR_NATIVE_SESSION\n");
        halt_forever();
    }
#endif

#if defined(JOSHOS_POWER_TEST_POWEROFF)
    power_off();
#elif defined(JOSHOS_POWER_TEST_REBOOT)
    power_reboot();
#endif

    input_repeat_state_t repeat_state;
    input_repeat_init(
        &repeat_state, timer_frequency_hz(), 500u, 50u);

    int keyboard_irq_proven = 0;
    int input_key_proven = 0;
    int input_repeat_proven = 0;
    int input_pointer_proven = 0;
    int input_button_proven = 0;
    for (;;) {
        e1000_poll();

        uint64_t now = timer_ticks();
        input_event_t repeat_event;
        if (input_repeat_advance(&repeat_state, now, &repeat_event)) {
            uint64_t interrupt_flags = interrupts_save_disable();
            (void)input_push_isr(&repeat_event);
            interrupts_restore(interrupt_flags);
        }

        input_event_t event;
        int handled = 0;
        while (input_pop(&event)) {
            handled = 1;
            if (event.type == INPUT_EVENT_KEY) {
                if (!event.repeat) {
                    input_repeat_handle_key(&repeat_state, &event, now);
                }
                if (event.repeat && event.pressed &&
                    !input_repeat_proven) {
                    serial_write("JOSHOS_INPUT_REPEAT_OK\n");
                    input_repeat_proven = 1;
                }
                if (event.pressed && event.character != 0) {
                    if (!input_key_proven) {
                        serial_write("JOSHOS_INPUT_KEY_OK\n");
                        input_key_proven = 1;
                    }
                    if (!keyboard_irq_proven &&
                        event.character == 'a' &&
                        keyboard_interrupt_count() != 0) {
                        serial_write("JOSHOS_KEYBOARD_IRQ_OK\n");
                        keyboard_irq_proven = 1;
                    }
                    shell_handle_key(event.character);
                }
            } else if (event.type == INPUT_EVENT_POINTER) {
                if (event.code == INPUT_POINTER_MOVE) {
                    if (!input_pointer_proven) {
                        serial_write("JOSHOS_INPUT_POINTER_OK\n");
                        input_pointer_proven = 1;
                    }
                } else if (!input_button_proven) {
                    serial_write("JOSHOS_INPUT_BUTTON_OK\n");
                    input_button_proven = 1;
                }
            }
        }

        if (!handled) {
            __asm__ volatile ("hlt");
        }
    }
}

static void report_boot_error(boot_status_t status) {
    switch (status) {
        case BOOT_UNSUPPORTED_PROTOCOL:
            serial_write("JOSHOS_ERROR_UNSUPPORTED_BOOT_PROTOCOL\n");
            break;
        case BOOT_INVALID_BOOT_INFO:
            serial_write("JOSHOS_ERROR_INVALID_BOOT_INFO\n");
            break;
        case BOOT_NO_MEMORY_MAP:
            serial_write("JOSHOS_ERROR_NO_MEMORY_MAP\n");
            break;
        case BOOT_NO_FRAMEBUFFER:
            serial_write("JOSHOS_ERROR_NO_FRAMEBUFFER\n");
            break;
        case BOOT_UNSUPPORTED_FRAMEBUFFER:
            serial_write("JOSHOS_ERROR_UNSUPPORTED_FRAMEBUFFER\n");
            break;
        case BOOT_NO_PHYSICAL_MAP:
            serial_write("JOSHOS_ERROR_NO_PHYSICAL_MAP\n");
            break;
        case BOOT_OK:
        default:
            serial_write("JOSHOS_ERROR_UNKNOWN_BOOT_STATE\n");
            break;
    }
}

void kmain(uint64_t loader_magic1, uint64_t loader_magic2, const void *loader_payload) {
    serial_init();
    serial_write("JOSHOS_KERNEL_ENTERED\n");
    serial_write("JOSHOS_KERNEL_SOURCE=" JOSH_SOURCE_REVISION "\n");

    cpu_features = cpu_detect();
    if (!cpu_required_features_present(&cpu_features)) {
        serial_write("JOSHOS_ERROR_CPU_FEATURES\n");
        halt_forever();
    }
    serial_write("JOSHOS_CPU_FEATURES_OK\n");

    if (!cpu_enable_nx(&cpu_features)) {
        serial_write("JOSHOS_ERROR_NX_ENABLE\n");
        halt_forever();
    }
    serial_write("JOSHOS_NX_OK\n");

    if (!gdt_init()) {
        serial_write("JOSHOS_ERROR_GDT_TSS_INIT\n");
        halt_forever();
    }
    serial_write("JOSHOS_GDT_TSS_OK\n");

    interrupts_init();
    serial_write("JOSHOS_IDT_OK\n");

#ifdef JOSHOS_FAULT_TEST_EARLY
    serial_write("JOSHOS_FAULT_TEST_EARLY\n");
    __asm__ volatile ("ud2");
#endif

    boot_status_t status = boot_context_init(&boot_context, loader_magic1, loader_magic2, loader_payload);
    if (status != BOOT_OK) {
        report_boot_error(status);
        halt_forever();
    }

    serial_write("JOSHOS_BOOT_ADAPTER_OK\n");
    if (boot_context.josh_raw_size == BOOT_JOSH_PREFIX_SIZE) {
        serial_write("JOSHOS_BOOT_ABI_SNAPSHOT_OK\n");
        serial_write("JOSHOS_BOOT_FIRMWARE_TYPE=");
        serial_write_hex64(boot_context.firmware_type);
        serial_write("\n");
        if (boot_context.loader_name[0]) {
            serial_write("JOSHOS_BOOT_LOADER=");
            serial_write(boot_context.loader_name);
            serial_write("\n");
        }
    } else {
        serial_write("JOSHOS_BOOT_LOADER=Limine\n");
    }

    if (boot_context.rsdp_phys != 0) {
        serial_write("JOSHOS_RSDP_OK\n");
    }
    if (boot_context.smbios_phys != 0) {
        serial_write("JOSHOS_SMBIOS_OK\n");
    }
    if (boot_context.command_line[0] != '\0') {
        serial_write("JOSHOS_CMDLINE_OK\n");
    }

    pmm_status_t pmm_status = pmm_init(&boot_context);
    if (pmm_status != PMM_OK) {
        serial_write("JOSHOS_ERROR_PMM_INIT\n");
        serial_write(pmm_status_string(pmm_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_PMM_OK\n");

    if (!pmm_self_test(4096)) {
        serial_write("JOSHOS_ERROR_PMM_STRESS\n");
        halt_forever();
    }
    serial_write("JOSHOS_PMM_STRESS_OK\n");

    uint64_t paging_root = 0;
    paging_status_t paging_status = paging_init(&boot_context, &paging_root);
    if (paging_status != PAGING_OK) {
        serial_write("JOSHOS_ERROR_PAGING_INIT\n");
        serial_write(paging_status_string(paging_status));
        serial_write("\n");
        halt_forever();
    }
    serial_write("JOSHOS_PAGING_TABLES_OK\n");

    paging_activate(paging_root, kernel_after_paging);
}
