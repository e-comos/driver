#include <slfd.h>
#include "ata_protocol.h"

#define ATA_PRIMARY_IO  0x1F0U
#define ATA_REG_DATA    0
#define ATA_REG_ERROR   1
#define ATA_REG_COUNT   2
#define ATA_REG_LBA0    3
#define ATA_REG_LBA8    4
#define ATA_REG_LBA16   5
#define ATA_REG_DEVICE  6
#define ATA_REG_STATUS  7
#define ATA_REG_COMMAND 7

#define ATA_STATUS_ERR  0x01U
#define ATA_STATUS_DRQ  0x08U
#define ATA_STATUS_DF   0x20U
#define ATA_STATUS_BSY  0x80U

#define ATA_CMD_IDENTIFY  0xECU
#define ATA_CMD_READ_PIO  0x20U
#define ATA_CMD_WRITE_PIO 0x30U

#define ATA_POLL_LIMIT 100000U
#define ATA_STACK_SIZE 0x4000U

static uint8_t ata_stack[ATA_STACK_SIZE]
    __attribute__((aligned(16), section(".data")));
static uint32_t ata_capacity_sectors;

static inline uint8_t ata_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void ata_outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint16_t ata_inw(uint16_t port)
{
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void ata_outw(uint16_t port, uint16_t value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

static void ata_copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t count)
{
    while (count--)
        *dst++ = *src++;
}

static void ata_delay(void)
{
    for (uint32_t i = 0; i < 4U; i++)
        (void)ata_inb((uint16_t)(ATA_PRIMARY_IO + ATA_REG_STATUS));
}

static int ata_wait_bsy_clear(void)
{
    for (uint32_t i = 0; i < ATA_POLL_LIMIT; i++) {
        uint8_t status = ata_inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
        if (status & ATA_STATUS_ERR)
            return ATA_ERR_IO;
        if (status & ATA_STATUS_DF)
            return ATA_ERR_IO;
        if (!(status & ATA_STATUS_BSY))
            return ATA_RESULT_OK;
    }
    return ATA_ERR_TIMEOUT;
}

static int ata_wait_drq(void)
{
    for (uint32_t i = 0; i < ATA_POLL_LIMIT; i++) {
        uint8_t status = ata_inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
        if (status & ATA_STATUS_ERR)
            return ATA_ERR_IO;
        if (status & ATA_STATUS_DF)
            return ATA_ERR_IO;
        if (!(status & ATA_STATUS_BSY) && (status & ATA_STATUS_DRQ))
            return ATA_RESULT_OK;
    }
    return ATA_ERR_TIMEOUT;
}

static int ata_wait_not_busy(void)
{
    for (uint32_t i = 0; i < ATA_POLL_LIMIT; i++) {
        uint8_t status = ata_inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
        if (status & ATA_STATUS_ERR)
            return ATA_ERR_IO;
        if (status & ATA_STATUS_DF)
            return ATA_ERR_IO;
        if (!(status & ATA_STATUS_BSY))
            return ATA_RESULT_OK;
    }
    return ATA_ERR_TIMEOUT;
}

static int ata_identify(uint32_t *sector_count)
{
    uint16_t identify[256];
    uint8_t status = ata_inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
    if (status == 0x00U || status == 0xFFU)
        return ATA_ERR_NO_DEVICE;

    ata_outb(ATA_PRIMARY_IO + ATA_REG_DEVICE, 0xA0U);
    ata_delay();
    ata_outb(ATA_PRIMARY_IO + ATA_REG_COUNT, 0);
    ata_outb(ATA_PRIMARY_IO + ATA_REG_LBA0, 0);
    ata_outb(ATA_PRIMARY_IO + ATA_REG_LBA8, 0);
    ata_outb(ATA_PRIMARY_IO + ATA_REG_LBA16, 0);
    ata_outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);

    for (uint32_t i = 0; i < ATA_POLL_LIMIT; i++) {
        status = ata_inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
        if (status == 0x00U || status == 0xFFU)
            return ATA_ERR_NO_DEVICE;
        if (status & ATA_STATUS_ERR)
            return ATA_ERR_NO_DEVICE;
        if (status & ATA_STATUS_DF)
            return ATA_ERR_IO;
        if (!(status & ATA_STATUS_BSY))
            break;
        if (i + 1U == ATA_POLL_LIMIT)
            return ATA_ERR_TIMEOUT;
    }

    /* A non-zero LBA mid/high signature denotes a non-ATA device. */
    if (ata_inb(ATA_PRIMARY_IO + ATA_REG_LBA8) != 0 ||
        ata_inb(ATA_PRIMARY_IO + ATA_REG_LBA16) != 0)
        return ATA_ERR_NO_DEVICE;

    int result = ata_wait_drq();
    if (result != ATA_RESULT_OK)
        return result == ATA_ERR_TIMEOUT ? ATA_ERR_NO_DEVICE : result;

    for (uint32_t i = 0; i < 256U; i++)
        identify[i] = ata_inw(ATA_PRIMARY_IO + ATA_REG_DATA);

    if (!(identify[49] & (1U << 9)))
        return ATA_ERR_NO_DEVICE;

    uint32_t sectors = (uint32_t)identify[60] |
                       ((uint32_t)identify[61] << 16);
    if (sectors == 0)
        return ATA_ERR_NO_DEVICE;
    if (sectors > ATA_LBA28_SECTOR_COUNT)
        sectors = ATA_LBA28_SECTOR_COUNT;
    *sector_count = sectors;
    return ATA_RESULT_OK;
}

static int ata_select_lba(uint32_t lba, uint32_t count)
{
    int result = ata_wait_not_busy();
    if (result != ATA_RESULT_OK)
        return result;

    ata_outb(ATA_PRIMARY_IO + ATA_REG_DEVICE,
             (uint8_t)(0xE0U | ((lba >> 24) & 0x0FU)));
    ata_outb(ATA_PRIMARY_IO + ATA_REG_COUNT, (uint8_t)count);
    ata_outb(ATA_PRIMARY_IO + ATA_REG_LBA0, (uint8_t)lba);
    ata_outb(ATA_PRIMARY_IO + ATA_REG_LBA8, (uint8_t)(lba >> 8));
    ata_outb(ATA_PRIMARY_IO + ATA_REG_LBA16, (uint8_t)(lba >> 16));
    ata_delay();
    return ata_wait_not_busy();
}

static int ata_read_sectors(uint32_t lba, uint32_t count, uint8_t *payload)
{
    int result = ata_validate_capacity(lba, count, ata_capacity_sectors);
    if (result != ATA_RESULT_OK)
        return result;

    result = ata_select_lba(lba, count);
    if (result != ATA_RESULT_OK)
        return result;

    ata_outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_READ_PIO);

    for (uint32_t sector = 0; sector < count; sector++) {
        result = ata_wait_drq();
        if (result != ATA_RESULT_OK)
            return result;
        for (uint32_t word = 0; word < ATA_SECTOR_SIZE / 2U; word++)
            ((uint16_t *)payload)[sector * (ATA_SECTOR_SIZE / 2U) + word] =
                ata_inw(ATA_PRIMARY_IO + ATA_REG_DATA);
    }
    return ATA_RESULT_OK;
}

static int ata_write_sectors(uint32_t lba, uint32_t count,
                             const uint8_t *payload)
{
    int result = ata_validate_capacity(lba, count, ata_capacity_sectors);
    if (result != ATA_RESULT_OK)
        return result;

    result = ata_select_lba(lba, count);
    if (result != ATA_RESULT_OK)
        return result;

    ata_outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

    for (uint32_t sector = 0; sector < count; sector++) {
        result = ata_wait_drq();
        if (result != ATA_RESULT_OK)
            return result;
        const uint16_t *words =
            (const uint16_t *)(payload + sector * ATA_SECTOR_SIZE);
        for (uint32_t word = 0; word < ATA_SECTOR_SIZE / 2U; word++)
            ata_outw(ATA_PRIMARY_IO + ATA_REG_DATA, words[word]);
        result = ata_wait_bsy_clear();
        if (result != ATA_RESULT_OK)
            return result;
    }
    return ATA_RESULT_OK;
}

static void ata_send_reply(const ipc_message_t *request, int32_t result,
                           const uint8_t *payload, uint32_t payload_size)
{
    uint8_t reply[ATA_REPLY_HEADER_SIZE + ATA_MAX_SECTORS * ATA_SECTOR_SIZE];

    *((int32_t *)reply) = result;
    if (result == ATA_RESULT_OK && payload && payload_size)
        ata_copy_bytes(reply + ATA_REPLY_HEADER_SIZE, payload, payload_size);

    uint32_t size = ATA_REPLY_HEADER_SIZE;
    if (result == ATA_RESULT_OK)
        size += payload_size;
    (void)ipc_send_msg(ATA_MSG_REPLY, request->sequence, request->source,
                       size, reply);
}

static void ata_send_info_reply(const ipc_message_t *request, int32_t result,
                                uint32_t sector_count)
{
    ata_info_reply_t reply = {
        .result = result,
        .sector_count = result == ATA_RESULT_OK ? sector_count : 0
    };
    (void)ipc_send_msg(ATA_MSG_INFO_REPLY, request->sequence, request->source,
                       (uint32_t)sizeof(reply), &reply);
}

static void ata_handle_request(ipc_message_t *msg)
{
    if (msg->type == ATA_MSG_INFO) {
        if (msg->size != 0) {
            ata_send_info_reply(msg, ATA_ERR_INVALID, 0);
            return;
        }
        ata_send_info_reply(msg, ATA_RESULT_OK, ata_capacity_sectors);
        return;
    }

    if (msg->size < ATA_REQUEST_HEADER_SIZE)
        return;

    const ata_request_t *request =
        (const ata_request_t *)(const void *)msg->data;
    if (msg->type == ATA_MSG_READ && msg->size != ATA_REQUEST_HEADER_SIZE) {
        ata_send_reply(msg, ATA_ERR_INVALID, 0, 0);
        return;
    }
    int result = ata_validate_capacity(request->lba, request->count,
                                       ata_capacity_sectors);
    if (result != ATA_RESULT_OK) {
        ata_send_reply(msg, result, 0, 0);
        return;
    }

    if (msg->type == ATA_MSG_READ) {
        uint8_t data[ATA_MAX_SECTORS * ATA_SECTOR_SIZE];
        result = ata_read_sectors(request->lba, request->count, data);
        if (result == ATA_RESULT_OK)
            ata_send_reply(msg, result, data,
                           request->count * ATA_SECTOR_SIZE);
        else
            ata_send_reply(msg, result, 0, 0);
        return;
    }

    if (msg->type == ATA_MSG_WRITE) {
        uint32_t required = ata_write_payload_size(request->count);
        if (msg->size != required) {
            ata_send_reply(msg, ATA_ERR_INVALID, 0, 0);
            return;
        }
        result = ata_write_sectors(
            request->lba, request->count, msg->data + ATA_REQUEST_HEADER_SIZE);
        ata_send_reply(msg, result, 0, 0);
    }
}

static void ata_register_service(void)
{
    uint32_t service_id = ATA_SERVICE_ID;
    (void)ipc_send_msg(ATA_MSG_SERVICE_READY, 0, 1,
                       (uint32_t)sizeof(service_id), &service_id);
}

static void ata_report_failure(void)
{
    uint32_t service_id = ATA_SERVICE_ID;
    (void)ipc_send_msg(ATA_MSG_SERVICE_FAILED, 0, 1,
                       (uint32_t)sizeof(service_id), &service_id);
}

static int ata_controller_present(void)
{
    return ata_identify(&ata_capacity_sectors) == ATA_RESULT_OK;
}

void ata_main(void)
{
    if (!ata_controller_present()) {
        ata_report_failure();
        for (;;)
            ;
    }
    ata_register_service();

    ipc_message_t message;
    for (;;) {
        if (ipc_receive_msg(&message, -1) != 0)
            continue;
        if (message.size > IPC_MAX_DATA_SIZE)
            continue;
        if (message.type == ATA_MSG_INFO || message.type == ATA_MSG_READ ||
            message.type == ATA_MSG_WRITE)
            ata_handle_request(&message);
    }
}

__attribute__((section(".text.entry"), naked))
void _start(void)
{
    __asm__ volatile(
        "mov %0, %%rsp\n\t"
        "call ata_main\n\t"
        :
        : "r"(ata_stack + ATA_STACK_SIZE)
        : "memory");
}
