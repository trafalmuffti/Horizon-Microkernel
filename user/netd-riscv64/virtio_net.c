/*
 * virtio_net.c - Virtio-net driver (legacy MMIO) for netd.
 *
 * See virtio_net.h for the shape of the thing. The register map
 * is the legacy virtio-mmio layout; the queues follow the legacy
 * split-ring layout, with the used ring page-aligned after the
 * descriptor table and available ring.
 */

#include "virtio_net.h"

#include <stddef.h>
#include <string.h>
#include <sys/mman.h>   /* pmap */

/* ── MMIO map ────────────────────────────────────────────────── */

#define VIRTIO_MMIO_BASE   0x10001000U  /* slot 0; 8 slots, 4 KiB apart */
#define VIRTIO_MMIO_SLOTS  8
#define VIRTIO_MAP_VA      ((uintptr_t)0x40000000) /* where netd maps the slots */

/* DMA carve-out: the top 2 MiB of the 128 MiB RAM (see header). */
#define DMA_PHYS           0x87E00000U
#define DMA_VA             ((uintptr_t)0x50000000)
#define DMA_SIZE           0x00200000U

#define REG_MAGIC          0x00
#define REG_VERSION        0x04
#define REG_DEVICE_ID      0x08
#define REG_FEATURES       0x10
#define REG_FEATURES_SEL   0x14
#define REG_DRIVER_FEAT    0x20
#define REG_DRIVER_FEAT_SEL 0x24
#define REG_GUEST_PAGE_SZ  0x28
#define REG_QUEUE_SEL      0x30
#define REG_QUEUE_NUM_MAX  0x34
#define REG_QUEUE_NUM      0x38
#define REG_QUEUE_ALIGN    0x3C
#define REG_QUEUE_PFN      0x40
#define REG_QUEUE_NOTIFY   0x50
#define REG_INT_STATUS     0x60
#define REG_INT_ACK        0x64
#define REG_STATUS         0x70
#define REG_CONFIG         0x100

#define VIRTIO_MAGIC       0x74726976U  /* "virt" */
#define DEVICE_ID_NET      1

#define STATUS_ACK         1
#define STATUS_DRIVER      2
#define STATUS_DRIVER_OK   4

#define NET_F_MAC          (1U << 5)

/* ── Split virtqueue layout (legacy) ─────────────────────────── */

#define VRING_DESC_F_WRITE 2

struct vring_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
};

struct vring_avail {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[];
};

struct vring_used_elem {
    uint32_t id;
    uint32_t len;
};

struct vring_used {
    uint16_t flags;
    uint16_t idx;
    struct vring_used_elem ring[];
};

#define QUEUE_MAX 128
#define RX_BUF_SIZE 2048
#define NET_HDR_SIZE 10   /* legacy virtio_net_hdr, no mergeable buffers */

/* DMA region layout (offsets from DMA_PHYS / DMA_VA). */
#define OFF_RX_QUEUE  0x00000
#define OFF_TX_QUEUE  0x03000
#define OFF_RX_BUFS   0x06000
#define OFF_TX_BUF    0x46000

/* The legacy ring layout: descriptors, then the available ring
 * (header, entries, and the trailing used_event field), padding
 * to the queue alignment, then the used ring. The sizes must
 * match the device's own arithmetic exactly. */
static uint32_t avail_bytes(uint16_t qsize)
{
    return (uint32_t)sizeof(struct vring_desc) * qsize
           + 3 * sizeof(uint16_t)
           + (uint32_t)sizeof(uint16_t) * qsize;
}

static uint32_t used_offset(uint16_t qsize)
{
    return (avail_bytes(qsize) + 0xFFFU) & ~0xFFFU;
}

static uint32_t queue_bytes(uint16_t qsize)
{
    return used_offset(qsize)
           + 3 * sizeof(uint16_t)
           + (uint32_t)sizeof(struct vring_used_elem) * qsize;
}

static volatile uint8_t *dma_va(uint32_t offset)
{
    return (volatile uint8_t *)(DMA_VA + offset);
}

static struct vring_desc *desc_at(virtio_net_t *dev, int q)
{
    (void)dev;
    uint32_t base = (q == 0) ? OFF_RX_QUEUE : OFF_TX_QUEUE;
    return (struct vring_desc *)(DMA_VA + base);
}

static struct vring_avail *avail_at(virtio_net_t *dev, int q)
{
    uint32_t base = (q == 0) ? OFF_RX_QUEUE : OFF_TX_QUEUE;
    return (struct vring_avail *)(DMA_VA + base
                                  + sizeof(struct vring_desc) * dev->qsize[q]);
}

static struct vring_used *used_at(virtio_net_t *dev, int q)
{
    uint32_t base = (q == 0) ? OFF_RX_QUEUE : OFF_TX_QUEUE;
    return (struct vring_used *)(DMA_VA + base + used_offset(dev->qsize[q]));
}

static void barrier(void)
{
    __asm ("fence" ::: "memory");
}

static uint32_t reg_read(virtio_net_t *dev, uint32_t off)
{
    return dev->regs[off / 4];
}

static void reg_write(virtio_net_t *dev, uint32_t off, uint32_t val)
{
    dev->regs[off / 4] = val;
}

/* ── Queue setup ─────────────────────────────────────────────── */

static int queue_setup(virtio_net_t *dev, int q, uint32_t dma_off)
{
    reg_write(dev, REG_QUEUE_SEL, (uint32_t)q);
    /* QUEUE_ALIGN cannot be trusted: QEMU does not implement the
     * read and returns 0. The legacy layout fixes the used-ring
     * alignment at the guest page size, which used_offset()
     * already assumes; only reject a device that reports an
     * alignment different from that. */
    uint32_t align = reg_read(dev, REG_QUEUE_ALIGN);
    if (align != 0 && align != 4096)
        return -1;
    uint32_t max = reg_read(dev, REG_QUEUE_NUM_MAX);
    if (max == 0)
        return -1;
    if (max > QUEUE_MAX)
        max = QUEUE_MAX;
    dev->qsize[q] = (uint16_t)max;

    memset((void *)dma_va(dma_off), 0, queue_bytes((uint16_t)max));
    reg_write(dev, REG_QUEUE_NUM, max);
    reg_write(dev, REG_QUEUE_PFN, (DMA_PHYS + dma_off) >> 12);
    dev->queue_phys[q] = DMA_PHYS + dma_off;
    return 0;
}

static void rx_post_all(virtio_net_t *dev)
{
    struct vring_avail *avail = avail_at(dev, 0);

    for (uint16_t i = 0; i != dev->qsize[0]; ++i) {
        struct vring_desc *d = &(desc_at(dev, 0)[i]);
        d->addr  = dev->rx_buf_phys + (uint32_t)i * RX_BUF_SIZE;
        d->len   = RX_BUF_SIZE;
        d->flags = VRING_DESC_F_WRITE;
        d->next  = 0;
        avail->ring[i] = i;
    }
    barrier();
    avail->idx = dev->qsize[0];
    barrier();
    reg_write(dev, REG_QUEUE_NOTIFY, 0);
}

/* ── Public API ──────────────────────────────────────────────── */

int virtio_net_init(virtio_net_t *dev)
{
    /* Map the virtio-mmio slots and the DMA carve-out. */
    if (!pmap((void *)VIRTIO_MAP_VA, VIRTIO_MMIO_BASE, 0x8000))
        return -1;
    if (!pmap((void *)DMA_VA, DMA_PHYS, DMA_SIZE))
        return -1;

    volatile uint32_t *slots = (volatile uint32_t *)VIRTIO_MAP_VA;
    int slot = -1;
    for (int i = 0; i != VIRTIO_MMIO_SLOTS; ++i) {
        volatile uint32_t *regs = slots + i * 1024;
        if (regs[REG_MAGIC / 4] == VIRTIO_MAGIC
            && regs[REG_DEVICE_ID / 4] == DEVICE_ID_NET) {
            slot = i;
            dev->regs = regs;
            break;
        }
    }
    if (slot < 0)
        return -1;
    dev->irq = slot + 1;   /* PLIC ids for the slots are 1..8 */

    /* Reset, then walk the status bits up. */
    reg_write(dev, REG_STATUS, 0);
    while (reg_read(dev, REG_STATUS) != 0)
        ;
    reg_write(dev, REG_STATUS, STATUS_ACK);
    reg_write(dev, REG_STATUS, STATUS_ACK | STATUS_DRIVER);

    /* Negotiate: the MAC feature, nothing else. Legacy devices
     * expose a single 32-bit feature word. */
    reg_write(dev, REG_FEATURES_SEL, 0);
    uint32_t offered = reg_read(dev, REG_FEATURES);
    reg_write(dev, REG_DRIVER_FEAT_SEL, 0);
    reg_write(dev, REG_DRIVER_FEAT, offered & NET_F_MAC);

    /* The device shifts QUEUE_PFN by the guest page size to find
     * the rings; QEMU leaves that shift at 0 until the guest sets
     * it, so without this the device reads its descriptors at the
     * raw PFN value (~0x87E00) instead of the DMA address. */
    reg_write(dev, REG_GUEST_PAGE_SZ, 4096);

    if (queue_setup(dev, 0, OFF_RX_QUEUE) < 0)
        return -1;
    if (queue_setup(dev, 1, OFF_TX_QUEUE) < 0)
        return -1;

    dev->rx_buf_phys = DMA_PHYS + OFF_RX_BUFS;
    dev->tx_buf_phys = DMA_PHYS + OFF_TX_BUF;
    dev->rx_last_used = 0;
    dev->tx_last_used = 0;

    /* The MAC lives in the device config space. */
    volatile uint8_t *config = (volatile uint8_t *)dev->regs + REG_CONFIG;
    for (int i = 0; i != 6; ++i)
        dev->mac[i] = config[i];

    rx_post_all(dev);

    reg_write(dev, REG_STATUS, STATUS_ACK | STATUS_DRIVER | STATUS_DRIVER_OK);
    return 0;
}

int virtio_net_rx(virtio_net_t *dev, uint8_t *buf, uint32_t len)
{
    struct vring_used *used = used_at(dev, 0);
    if (dev->rx_last_used == used->idx)
        return 0;

    struct vring_used_elem elem = used->ring[dev->rx_last_used % dev->qsize[0]];
    dev->rx_last_used++;
    barrier();

    if (elem.len <= NET_HDR_SIZE || elem.id >= dev->qsize[0])
        return -1;

    uint32_t frame_len = elem.len - NET_HDR_SIZE;
    if (frame_len > len)
        frame_len = len;
    const uint8_t *src = (const uint8_t *)(DMA_VA + OFF_RX_BUFS
                                           + elem.id * RX_BUF_SIZE
                                           + NET_HDR_SIZE);
    memcpy(buf, src, frame_len);

    /* Hand the buffer back to the device. */
    struct vring_avail *avail = avail_at(dev, 0);
    avail->ring[avail->idx % dev->qsize[0]] = (uint16_t)elem.id;
    barrier();
    avail->idx++;
    barrier();
    reg_write(dev, REG_QUEUE_NOTIFY, 0);

    return (int)frame_len;
}

int virtio_net_tx(virtio_net_t *dev, const uint8_t *buf, uint16_t len)
{
    uint8_t *stage = (uint8_t *)(DMA_VA + OFF_TX_BUF);
    memset(stage, 0, NET_HDR_SIZE);
    memcpy(stage + NET_HDR_SIZE, buf, len);

    struct vring_desc *d = &(desc_at(dev, 1)[0]);
    d->addr  = dev->tx_buf_phys;
    d->len   = (uint32_t)len + NET_HDR_SIZE;
    d->flags = 0;
    d->next  = 0;

    struct vring_avail *avail = avail_at(dev, 1);
    avail->ring[avail->idx % dev->qsize[1]] = 0;
    barrier();
    avail->idx++;
    barrier();
    reg_write(dev, REG_QUEUE_NOTIFY, 1);

    /* The NE2000's transmit is fire-and-forget from the caller's
     * side too once queued, but the staging buffer is singular:
     * wait until the device has consumed it. */
    struct vring_used *used = used_at(dev, 1);
    uint32_t spins = 0;
    while (dev->tx_last_used == used->idx) {
        if (++spins > 1000000U)
            return -1;
    }
    dev->tx_last_used = used->idx;
    return 0;
}

void virtio_net_irq_ack(virtio_net_t *dev)
{
    uint32_t status = reg_read(dev, REG_INT_STATUS);
    if (status)
        reg_write(dev, REG_INT_ACK, status);
}
