#include "smp.h"
#include "apic.h"
#include "paging.h"
#include "interrupts.h"
#include "gdt.h"
#include "timer.h"
#include "pmm.h"
#include "heap.h"
#include "scheduler.h"
#include "serial.h"
#include <stddef.h>
#include <stdint.h>

#define SMP_IPI_WAIT_SPINS 10000000u

static smp_cpu_info_t cpu_infos[SMP_MAX_CPUS];
static uint32_t cpu_count;
static uint32_t bsp_index;
static int initialised;
static uint64_t fault_tops[SMP_MAX_CPUS];
static uint64_t trampoline_phys;
static uint32_t work_epoch;
static uint32_t release_work;
static uint32_t echo_target = UINT32_MAX;
typedef struct {
    uint64_t frame;
    uintptr_t allocation;
    uint32_t ready;
    uint32_t done;
    uint32_t ok;
} ap_work_t;
static ap_work_t work[SMP_MAX_CPUS];

extern const uint8_t ap_trampoline_start[], ap_trampoline_end[];
extern const uint8_t ap_trampoline_gdtr[], ap_trampoline_gdt[];
extern const uint8_t ap_trampoline_far32[], ap_trampoline_far64[];
extern const uint8_t ap_trampoline_pm[], ap_trampoline_lm[];
extern const uint8_t ap_trampoline_cr3[], ap_trampoline_stack[];
extern const uint8_t ap_trampoline_entry[], ap_trampoline_index[];

static void put_field(uint8_t *page, const uint8_t *symbol, uint64_t value, uint32_t bytes) {
    size_t offset = (size_t)((uintptr_t)symbol - (uintptr_t)ap_trampoline_start);
    for (uint32_t i = 0; i < bytes; ++i) page[offset + i] = (uint8_t)(value >> (i * 8u));
}
static uint64_t low_address(const uint8_t *symbol) {
    return trampoline_phys + ((uintptr_t)symbol - (uintptr_t)ap_trampoline_start);
}

/* Hold independent live allocations on every CPU at a barrier. The BSP checks
 * they are unique before releasing them into concurrent allocator stress. */
static void work_begin(uint32_t index) {
    ap_work_t *w = &work[index];
    w->frame = pmm_alloc_frame();
    uint8_t *mem = kmalloc(64);
    w->allocation = (uintptr_t)mem;
    w->ok = w->frame != UINT64_MAX && mem;
    if (w->ok) {
        uint64_t *data = paging_direct_pointer(w->frame);
        if (!data) w->ok = 0;
        else {
            *data = UINT64_C(0x51a70000) + index;
            for (unsigned j = 0; j < 64; ++j) mem[j] = (uint8_t)(index + j);
        }
    }
    __atomic_store_n(&w->ready, 1u, __ATOMIC_RELEASE);
}
static int work_finish(uint32_t index) {
    ap_work_t *w = &work[index];
    uint8_t *mem = (uint8_t *)w->allocation;
    int ok = w->ok != 0;
    if (ok) {
        uint64_t *data = paging_direct_pointer(w->frame);
        if (!data || *data != UINT64_C(0x51a70000) + index) ok = 0;
        for (unsigned j = 0; j < 64; ++j)
            if (mem[j] != (uint8_t)(index + j)) ok = 0;
    }
    if (w->frame != UINT64_MAX && pmm_free_frame(w->frame) != PMM_OK) ok = 0;
    if (mem && kfree(mem) != HEAP_OK) ok = 0;
    /* Each CPU executes and switches two local kernel threads independently.
     * The stacks were warmed before the accounting baseline. */
    if (!scheduler_self_test()) ok = 0;
    for (uint32_t j = 0; j < 64u; ++j) {
        uint64_t frame = pmm_alloc_frame();
        uint8_t *v = kzalloc(96);
        if (frame == UINT64_MAX || !v) ok = 0;
        if (v) {
            for (unsigned k = 0; k < 96; ++k) if (v[k] != 0) ok = 0;
            if (kfree(v) != HEAP_OK) ok = 0;
        }
        if (frame != UINT64_MAX && pmm_free_frame(frame) != PMM_OK) ok = 0;
    }
    w->ok = (uint32_t)ok;
    __atomic_store_n(&w->done, 1u, __ATOMIC_RELEASE);
    return ok;
}

static __attribute__((noreturn)) void smp_ap_entry(uint32_t index) {
    if (index >= cpu_count || index == bsp_index ||
        !gdt_init_ap(index, cpu_infos[index].stack_top, fault_tops[index]))
        goto failed;
    interrupts_load_current_cpu();
    if (apic_init_current_cpu() != APIC_OK ||
        apic_local_id() != cpu_infos[index].apic_id) goto failed;
    /* This CPU no longer needs the identity-mapped bootstrap instructions. */
    __asm__ volatile ("invlpg (%0)" :: "r"(trampoline_phys) : "memory");
    scheduler_init();
    if (!scheduler_self_test()) goto failed;
    __atomic_store_n(&cpu_infos[index].state, SMP_CPU_ONLINE, __ATOMIC_RELEASE);
    uint32_t seen = 0;
    for (;;) {
        /* Check with IRQs disabled and use STI/HLT to avoid a lost wakeup. */
        interrupts_disable();
        uint32_t epoch = __atomic_load_n(&work_epoch, __ATOMIC_ACQUIRE);
        if (epoch != seen) {
            seen = epoch;
            interrupts_enable();
            work_begin(index);
            while (!__atomic_load_n(&release_work, __ATOMIC_ACQUIRE))
                __asm__ volatile ("pause");
            (void)work_finish(index);
        } else {
            __asm__ volatile ("sti; hlt" ::: "memory");
        }
    }
failed:
    if (index < cpu_count)
        __atomic_store_n(&cpu_infos[index].state, SMP_CPU_FAILED, __ATOMIC_RELEASE);
    for (;;) __asm__ volatile ("cli; hlt");
}

static int start_ap(uint32_t index) {
    smp_cpu_info_t *cpu = &cpu_infos[index];
    if (cpu->apic_id > 255u ||
        paging_ap_bootstrap_mapping(trampoline_phys, 0) != PAGING_OK) return 0;
    uint8_t *page = paging_direct_pointer(trampoline_phys);
    size_t size = (size_t)((uintptr_t)ap_trampoline_end - (uintptr_t)ap_trampoline_start);
    if (!page || !size || size > 4096u) return 0;
    for (size_t i = 0; i < size; ++i) page[i] = ap_trampoline_start[i];
    put_field(page, ap_trampoline_gdtr + 2, low_address(ap_trampoline_gdt), 4);
    put_field(page, ap_trampoline_far32, low_address(ap_trampoline_pm), 4);
    put_field(page, ap_trampoline_far64, low_address(ap_trampoline_lm), 4);
    put_field(page, ap_trampoline_cr3, paging_current_root(), 4);
    put_field(page, ap_trampoline_stack, cpu->stack_top, 8);
    put_field(page, ap_trampoline_entry, (uint64_t)(uintptr_t)smp_ap_entry, 8);
    put_field(page, ap_trampoline_index, index, 4);
    if (paging_ap_bootstrap_mapping(trampoline_phys, 1) != PAGING_OK) return 0;
    __atomic_store_n(&cpu->state, SMP_CPU_STARTING, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint32_t sipi = 0x600u | (uint32_t)(trampoline_phys >> 12);
    if (apic_send_boot_ipi(cpu->apic_id, 0xc500u) != APIC_OK ||
        !timer_sleep_ms(10) ||
        apic_send_boot_ipi(cpu->apic_id, 0x8500u) != APIC_OK ||
        !timer_sleep_ms(10) ||
        apic_send_boot_ipi(cpu->apic_id, sipi) != APIC_OK ||
        !timer_sleep_ms(10)) return 0;
    if (__atomic_load_n(&cpu->state, __ATOMIC_ACQUIRE) == SMP_CPU_STARTING &&
        apic_send_boot_ipi(cpu->apic_id, sipi) != APIC_OK) return 0;
    uint64_t deadline = timer_now_ns() + UINT64_C(2000000000);
    while (__atomic_load_n(&cpu->state, __ATOMIC_ACQUIRE) == SMP_CPU_STARTING &&
           timer_now_ns() < deadline) __asm__ volatile ("hlt");
    return __atomic_load_n(&cpu->state, __ATOMIC_ACQUIRE) == SMP_CPU_ONLINE;
}


static void smp_ipi_interrupt(uint8_t vector, void *context) {
    (void)vector;
    (void)context;

    uint32_t local_id = apic_local_id();
    for (uint32_t i = 0; i < cpu_count; ++i) {
        if (cpu_infos[i].apic_id == local_id) {
            __atomic_add_fetch(
                &cpu_infos[i].ipi_count, 1u, __ATOMIC_RELAXED);
            if (i != bsp_index &&
                __atomic_load_n(&echo_target, __ATOMIC_ACQUIRE) == i)
                (void)apic_send_ipi(cpu_infos[bsp_index].apic_id, SMP_IPI_VECTOR);
            return;
        }
    }
}

smp_status_t smp_init(
    const acpi_platform_info_t *platform,
    uint32_t bsp_apic_id
) {
    initialised = 0;
    cpu_count = 0;
    bsp_index = UINT32_MAX;

    if (!platform || platform->cpu_count == 0) return SMP_BAD_ARGUMENT;
    if (platform->cpu_count > SMP_MAX_CPUS) return SMP_TOO_MANY_CPUS;

    if (!smp_build_topology(
            platform,
            bsp_apic_id,
            cpu_infos,
            SMP_MAX_CPUS,
            &cpu_count,
            &bsp_index)) {
        return SMP_BSP_NOT_FOUND;
    }

    for (uint32_t i = 0; i < cpu_count; ++i) {
        uint64_t base;
        if (paging_alloc_guarded_stack(SMP_KERNEL_STACK_BYTES / 4096u, &base) != PAGING_OK ||
            !paging_verify_guarded_stack(base, SMP_KERNEL_STACK_BYTES / 4096u))
            return SMP_NO_MEMORY;
        cpu_infos[i].stack_base = base;
        cpu_infos[i].stack_top =
            cpu_infos[i].stack_base + SMP_KERNEL_STACK_BYTES;
        if (i != bsp_index) {
            uint64_t fault;
            if (paging_alloc_guarded_stack(4u, &fault) != PAGING_OK) return SMP_NO_MEMORY;
            fault_tops[i] = fault + 4u * 4096u;
        }
    }

    if (!interrupts_register_handler(
            SMP_IPI_VECTOR, smp_ipi_interrupt, 0)) {
        return SMP_INTERRUPT_SETUP_FAILED;
    }

    initialised = 1;
    return SMP_OK;
}

uint32_t smp_cpu_count(void) {
    return initialised ? cpu_count : 0;
}

uint32_t smp_online_cpu_count(void) {
    if (!initialised) return 0;
    uint32_t online = 0;
    for (uint32_t i = 0; i < cpu_count; ++i) {
        smp_cpu_state_t state = __atomic_load_n(&cpu_infos[i].state, __ATOMIC_ACQUIRE);
        if (state == SMP_CPU_BSP_ONLINE || state == SMP_CPU_ONLINE) {
            online++;
        }
    }
    return online;
}

const smp_cpu_info_t *smp_cpu(uint32_t index) {
    if (!initialised || index >= cpu_count) return 0;
    return &cpu_infos[index];
}

const smp_cpu_info_t *smp_current_cpu(void) {
    if (!initialised) return 0;
    uint32_t local_id = apic_local_id();
    for (uint32_t i = 0; i < cpu_count; ++i) {
        if (cpu_infos[i].apic_id == local_id) return &cpu_infos[i];
    }
    return 0;
}

int smp_self_ipi_test(void) {
    if (!initialised || bsp_index >= cpu_count ||
        !interrupts_are_enabled()) {
        return 0;
    }

    smp_cpu_info_t *bsp = &cpu_infos[bsp_index];
    uint64_t before =
        __atomic_load_n(&bsp->ipi_count, __ATOMIC_RELAXED);

    if (apic_send_ipi(bsp->apic_id, SMP_IPI_VECTOR) != APIC_OK) {
        return 0;
    }

    for (uint32_t i = 0; i < SMP_IPI_WAIT_SPINS; ++i) {
        if (__atomic_load_n(
                &bsp->ipi_count, __ATOMIC_RELAXED) > before) {
            return 1;
        }
        __asm__ volatile ("pause");
    }
    return 0;
}

/* BSP only, after PIT ticks and interrupt delivery have been verified. */
int smp_start_and_test(void) {
    if (!initialised || bsp_index >= cpu_count || !interrupts_are_enabled()) return 0;
    if (cpu_count == 1u) {
        serial_write("JOSHOS_SMP_SINGLE_CPU_OK\n");
        return 1;
    }
    trampoline_phys = paging_find_ap_bootstrap_page();
    if (!trampoline_phys) {
        serial_write("JOSHOS_ERROR_AP_TRAMPOLINE_PAGE\n");
        return 0;
    }
    for (uint32_t i = 0; i < cpu_count; ++i) {
        if (i == bsp_index) continue;
        if (!start_ap(i)) {
            serial_write("JOSHOS_ERROR_AP_STARTUP=");
            serial_write_hex64(cpu_infos[i].apic_id);
            serial_write("\n");
            return 0;
        }
    }
    paging_release_ap_bootstrap_mapping(trampoline_phys);
    if (smp_online_cpu_count() != cpu_count) return 0;
    serial_write("JOSHOS_SMP_AP_STARTUP_OK\n");

    /* Serialize round trips: the same APIC vector may coalesce if multiple
     * APs send it to the BSP simultaneously. Test each AP individually. */
    for (uint32_t i = 0; i < cpu_count; ++i) {
        if (i == bsp_index) continue;
        uint64_t before_ap = __atomic_load_n(&cpu_infos[i].ipi_count, __ATOMIC_RELAXED);
        uint64_t before_bsp = __atomic_load_n(&cpu_infos[bsp_index].ipi_count, __ATOMIC_RELAXED);
        __atomic_store_n(&echo_target, i, __ATOMIC_RELEASE);
        if (apic_send_ipi(cpu_infos[i].apic_id, SMP_IPI_VECTOR) != APIC_OK) return 0;
        uint64_t echo_deadline = timer_now_ns() + UINT64_C(1000000000);
        while ((__atomic_load_n(&cpu_infos[i].ipi_count, __ATOMIC_RELAXED) == before_ap ||
                __atomic_load_n(&cpu_infos[bsp_index].ipi_count, __ATOMIC_RELAXED) == before_bsp) &&
               timer_now_ns() < echo_deadline) __asm__ volatile ("hlt");
        __atomic_store_n(&echo_target, UINT32_MAX, __ATOMIC_RELEASE);
        if (__atomic_load_n(&cpu_infos[i].ipi_count, __ATOMIC_RELAXED) == before_ap ||
            __atomic_load_n(&cpu_infos[bsp_index].ipi_count, __ATOMIC_RELAXED) == before_bsp) return 0;
    }
    serial_write("JOSHOS_SMP_CROSS_CPU_IPI_OK\n");

    pmm_stats_t pmm_before = pmm_stats();
    heap_stats_t heap_before = heap_stats();
    uint64_t ipi_before[SMP_MAX_CPUS];
    for (uint32_t i = 0; i < cpu_count; ++i) {
        work[i] = (ap_work_t){0};
        ipi_before[i] = __atomic_load_n(&cpu_infos[i].ipi_count, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&release_work, 0u, __ATOMIC_RELAXED);
    __atomic_add_fetch(&work_epoch, 1u, __ATOMIC_RELEASE);
    int ok = 1;
    for (uint32_t i = 0; i < cpu_count; ++i)
        if (i != bsp_index && apic_send_ipi(cpu_infos[i].apic_id, SMP_IPI_VECTOR) != APIC_OK)
            ok = 0;
    work_begin(bsp_index);
    uint64_t deadline = timer_now_ns() + UINT64_C(2000000000);
    for (uint32_t i = 0; i < cpu_count; ++i) {
        while (!__atomic_load_n(&work[i].ready, __ATOMIC_ACQUIRE) &&
               timer_now_ns() < deadline) __asm__ volatile ("hlt");
        if (!__atomic_load_n(&work[i].ready, __ATOMIC_ACQUIRE) || !work[i].ok) {
            ok = 0;
            continue;
        }
        for (uint32_t j = 0; j < i; ++j) {
            if (!__atomic_load_n(&work[j].ready, __ATOMIC_ACQUIRE) ||
                work[i].frame == work[j].frame ||
                work[i].allocation == work[j].allocation) ok = 0;
        }
    }
    __atomic_store_n(&release_work, 1u, __ATOMIC_RELEASE);
    if (!work_finish(bsp_index)) ok = 0;
    deadline = timer_now_ns() + UINT64_C(2000000000);
    for (uint32_t i = 0; i < cpu_count; ++i) {
        while (!__atomic_load_n(&work[i].done, __ATOMIC_ACQUIRE) &&
               timer_now_ns() < deadline) __asm__ volatile ("hlt");
        if (!__atomic_load_n(&work[i].done, __ATOMIC_ACQUIRE) || !work[i].ok) ok = 0;
    }
    for (uint32_t i = 0; i < cpu_count; ++i)
        if (i != bsp_index &&
            __atomic_load_n(&cpu_infos[i].ipi_count, __ATOMIC_RELAXED) <= ipi_before[i]) ok = 0;

    heap_stats_t heap_after = heap_stats();
    pmm_stats_t pmm_after = pmm_stats();
    if (heap_after.active_allocations != heap_before.active_allocations ||
        heap_after.allocated_payload_bytes != heap_before.allocated_payload_bytes ||
        heap_after.total_region_bytes < heap_before.total_region_bytes ||
        pmm_before.free_frames < pmm_after.free_frames ||
        pmm_before.free_frames - pmm_after.free_frames !=
          (heap_after.total_region_bytes - heap_before.total_region_bytes) / PMM_PAGE_SIZE)
        ok = 0;
    if (!ok) return 0;
    serial_write("JOSHOS_SMP_ALLOCATOR_SCHEDULER_OK\n");
    serial_write("JOSHOS_SMP_INDEPENDENT_WORK_OK\n");
    serial_write("JOSHOS_SMP_ONLINE_COUNT=");
    serial_write_hex64(smp_online_cpu_count());
    serial_write("\n");
    return 1;
}

const char *smp_status_string(smp_status_t status) {
    switch (status) {
        case SMP_OK: return "ok";
        case SMP_BAD_ARGUMENT: return "bad argument";
        case SMP_BSP_NOT_FOUND: return "BSP missing from ACPI topology";
        case SMP_TOO_MANY_CPUS: return "CPU topology exceeds kernel limit";
        case SMP_NO_MEMORY: return "per-CPU stack allocation failed";
        case SMP_INTERRUPT_SETUP_FAILED: return "IPI interrupt setup failed";
        case SMP_IPI_FAILED: return "IPI send failed";
        case SMP_TIMEOUT: return "SMP operation timed out";
        default: return "unknown SMP error";
    }
}
