# BOARDINFO(8)

## NAME

boardinfo - what the board's EEPROM says about it

## SYNOPSIS

    boardinfo [-x]

## DESCRIPTION

**boardinfo** reads the VisionFive 2's EEPROM (0x50 on /dev/i2c5,
i2c(4)) and decodes StarFive's record: its format, the vendor, the
product string (VF7110A1-*YYWW*-*D*...-*serial*), from it the serial
number, the week the board was made and its memory, the PCB and BOM
revisions, and the MAC addresses of eth0 and eth1, with each part's
CRC checked. U-Boot reads the same record and puts the MAC addresses
into the device tree the kernel takes them from. **-x** prints the
record's 256 bytes first.

## EXIT STATUS

0, or 1 when there is no /dev/i2c5, no answer at 0x50 or no record.

## EXAMPLES

    # boardinfo
    record     version 2, 2 atoms, 136 bytes
    vendor     StarFive Technology Co., Ltd.
    product    VF7110A1-2249-D004E000-00000783 (crc ok)
    serial     00000783
    made       2022, week 49
    memory     4 GB
    revision   PCB 0xa1, BOM A (crc ok)
    eth0 MAC   6c:cf:39:00:19:7b
    eth1 MAC   6c:cf:39:00:19:7c

## SEE ALSO

i2c(4), i2c(8)
