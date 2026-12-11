#pragma once

#include <stdint.h>

/* Virtio-net over the legacy MMIO transport, for QEMU's virt
 * machine. This is the RISC-V port's answer to ne2000.h: the
 * daemon's main.c talks to the two headers' drivers through the
 * same shape of API (init / rx / tx / irq_ack, MAC in the state
 * struct), but everything else differs — the device is found by
 * scanning the virtio-mmio slots, registers are memory-mapped,
 * and the queues live in host RAM the device DMAs into.
 *
 * DMA memory: Horizon gives a driver no way to learn the
 * physical address behind vmap(), so the queues and buffers live
 * in a fixed carve-out at the top of RAM (see virtio_net.c),
 * mapped in with pmap(). The kernel's allocator hands pages out
 * from the bottom of RAM upward, so the carve-out is only
 * reached after ~126 MiB of allocations. */

typedef struct {
    volatile uint32_t *regs;  /* MMIO registers of the chosen slot */
    uint32_t queue_phys[2];   /* physical base of each virtqueue   */
    uint32_t rx_buf_phys;     /* physical base of the RX buffers   */
    uint32_t tx_buf_phys;     /* physical TX staging buffer        */
    uint16_t qsize[2];        /* entries per queue                 */
    uint16_t rx_last_used;    /* next used-ring slot to consume    */
    uint16_t tx_last_used;
    uint8_t  mac[6];          /* MAC address from config space     */
    int      irq;             /* PLIC interrupt (slot index + 1)   */
} virtio_net_t;

/**
 * virtio_net_init - Find and initialise the virtio-net device.
 * @dev : pointer to driver state (zeroed by the caller).
 * Returns 0 on success, -1 if no network device is present.
 */
int virtio_net_init(virtio_net_t *dev);

/**
 * virtio_net_rx - Receive one Ethernet frame.
 * Returns the frame length (> 0), 0 if none is waiting, or a
 * negative value on error. The virtio header is stripped.
 */
int virtio_net_rx(virtio_net_t *dev, uint8_t *buf, uint32_t len);

/**
 * virtio_net_tx - Transmit one Ethernet frame.
 * Returns 0 on success, negative on error. Blocks until the
 * device has consumed the buffer.
 */
int virtio_net_tx(virtio_net_t *dev, const uint8_t *buf, uint16_t len);

/**
 * virtio_net_irq_ack - Acknowledge a device interrupt.
 */
void virtio_net_irq_ack(virtio_net_t *dev);
