#include <assert.h>
#include <stdint.h>
#include "ata_protocol.h"

int main(void)
{
    assert(ATA_MSG_INFO == 0x4104u);
    assert(ATA_MSG_INFO_REPLY == 0x4105u);
    assert(ATA_MAX_SECTORS == 7);
    assert(ata_read_payload_size(7) == 3588);
    assert(ata_write_payload_size(7) == 3592);
    assert(ata_read_payload_size(8) == 0);
    assert(ata_write_payload_size(0) == 0);
    assert(ATA_INFO_REPLY_SIZE == 8);

    assert(ata_validate_range(0, 1) == ATA_RESULT_OK);
    assert(ata_validate_range(ATA_LBA28_MAX, 1) == ATA_RESULT_OK);
    assert(ata_validate_range(ATA_LBA28_MAX, 2) == ATA_ERR_NO_SPACE);
    assert(ata_validate_range(ATA_LBA28_MAX - 6U, 7) == ATA_RESULT_OK);
    assert(ata_validate_range(0, 8) == ATA_ERR_INVALID);
    assert(ata_validate_range(ATA_LBA28_MAX + 1U, 1) == ATA_ERR_INVALID);
    assert(ata_validate_capacity(0, 1, 1) == ATA_RESULT_OK);
    assert(ata_validate_capacity(7, 1, 8) == ATA_RESULT_OK);
    assert(ata_validate_capacity(8, 1, 8) == ATA_ERR_NO_SPACE);
    assert(ata_validate_capacity(0, 1, 0) == ATA_ERR_NO_DEVICE);

    assert(sizeof(ata_request_t) == 8);
    assert(sizeof(ata_reply_t) == 4);
    assert(sizeof(ata_info_reply_t) == ATA_INFO_REPLY_SIZE);
    return 0;
}
