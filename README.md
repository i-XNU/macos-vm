Boot macOS under Mac virtualization.

We boot into a Single-User Mode shell provided by the macOS operating system.

The Macs depicted in the tables below are supported. Other versions work, but we only provide fully tested support for these versions.

| Mac model       | Identifier     | Chip     | Board Config | Board ID | macOS version | Build ID |
| ---             | ---            | ---      | ---          | ---      | ---           | ---      |
| Mac mini        | Macmini9,1     | M1       | J274AP       | 0x22     | 11.0.1        | 20B29    |
| MacBook Pro 14" | MacBookPro18,3 | M1 Pro   | J314sAP      | 0x08     | 12.0.1        | 21A559   |
| MacBook Pro 16" | MacBookPro18,1 | M1 Pro   | J316sAP      | 0x0A     | 12.0.1        | 21A559   |
| MacBook Pro 14" | MacBookPro18,4 | M1 Max   | J314cAP      | 0x08     | 12.0.1        | 21A559   |
| MacBook Pro 16" | MacBookPro18,2 | M1 Max   | J316cAP      | 0x0A     | 12.0.1        | 21A559   |
| Mac Studio      | Mac13,1        | M1 Max   | J375cAP      | 0x04     | 12.3          | 21E230   |
| Mac Studio      | Mac13,2        | M1 Ultra | J375dAP      | 0x0C     | 12.3          | 21E230   |
| MacBook Air 13" | Mac14,2        | M2       | J413AP       | 0x28     | 12.4          | 21F2081  |
| MacBook Pro 13" | Mac14,7        | M2       | J493AP       | 0x2A     | 12.4          | 21F2081  |

The following Macs do not fully work yet.

| Mac model       | Identifier     | Chip     | Board Config | Board ID | macOS version | Build ID |
| ---             | ---            | ---      | ---          | ---      | ---           | ---      |
| Mac mini        | Mac14,3        | M2       | J473AP       | 0x24     | 13.2          | 22D49    |
| MacBook Pro 14" | Mac14,9        | M2 Pro   | J414sAP      | 0x04     | 13.2          | 22D49    |
| MacBook Pro 16" | Mac14,10       | M2 Pro   | J416sAP      | 0x06     | 13.2          | 22D49    |
| Mac mini        | Mac14,12       | M2 Pro   | J474sAP      | 0x02     | 13.2          | 22D49    |
| MacBook Pro 14" | Mac14,5        | M2 Max   | J414cAP      | 0x04     | 13.2          | 22D49    |
| MacBook Pro 16" | Mac14,6        | M2 Max   | J416cAP      | 0x06     | 13.2          | 22D49    |
| Mac Studio      | Mac14,13       | M2 Max   | J475cAP      | 0x0A     | 13.4          | 22F2073  |
| Mac Studio      | Mac14,14       | M2 Ultra | J475dAP      | 0x0A     | 13.4          | 22F2073  |
| MacBook Pro 14" | Mac15,3        | M3       | J504AP       | 0x22     | 14.1          | 23B2077  |
| MacBook Air 13" | Mac15,12       | M3       | J613AP       | 0x30     | 14.4          | 23E214   |
| MacBook Air 15" | Mac15,13       | M3       | J615AP       | 0x32     | 14.4          | 23E214   |
| MacBook Pro 14" | Mac15,6        | M3 Pro   | J514sAP      | 0x04     | 14.1          | 23B2077  |
| MacBook Pro 16" | Mac15,7        | M3 Pro   | J516sAP      | 0x06     | 14.1          | 23B2077  |
| MacBook Pro 14" | Mac15,8        | M3 Max   | J514cAP      | 0x44     | 14.1          | 23B2077  |
| MacBook Pro 16" | Mac15,9        | M3 Max   | J516cAP      | 0x46     | 14.1          | 23B2077  |
| MacBook Pro 14" | Mac15,10       | M3 Max   | J514mAP      | 0x44     | 14.1          | 23B2077  |
| MacBook Pro 16" | Mac15,11       | M3 Max   | J516mAP      | 0x46     | 14.1          | 23B2077  |
| Mac Studio      | Mac15,14       | M3 Ultra | J575dAP      | 0x44     | 15.3.2        | 24D2082  |
| Mac mini        | Mac16,10       | M4       | J773gAP      | 0x2A     | 15.1          | 24B2083  |
| MacBook Pro 14" | Mac16,1        | M4       | J604AP       | 0x22     | 15.1          | 24B2083  |
| MacBook Air 13" | Mac16,12       | M4       | J713AP       | 0x2C     | 15.3.2        | 24D2082  |
| MacBook Air 15" | Mac16,13       | M4       | J715AP       | 0x2E     | 15.3.2        | 24D2082  |
| Mac mini        | Mac16,11       | M4 Pro   | J773sAP      | 0x02     | 15.1          | 24B2083  |
| MacBook Pro 14" | Mac16,8        | M4 Pro   | J614sAP      | 0x04     | 15.1          | 24B2083  |
| MacBook Pro 16" | Mac16,7        | M4 Pro   | J616sAP      | 0x06     | 15.1          | 24B2083  |
| MacBook Pro 14" | Mac16,6        | M4 Max   | J614cAP      | 0x04     | 15.1          | 24B2083  |
| MacBook Pro 16" | Mac16,5        | M4 Max   | J616cAP      | 0x06     | 15.1          | 24B2083  |
| Mac Studio      | Mac16,9        | M4 Max   | J575cAP      | 0x02     | 15.3.2        | 24D2082  |
| MacBook Pro 14" | Mac17,2        | M5       | J704AP       | 0x22     | 26.0.1        | 25A8364  |
| MacBook Air 13" | Mac17,3        | M5       | J813AP       | 0x24     | 26.3.1        | 25D2128  |
| MacBook Air 15" | Mac17,4        | M5       | J815AP       | 0x26     | 26.3.1        | 25D2128  |
| Mac mini        | Mac17,16       | M5 Pro   | J873sAP      | 0x02     | 27.0          | 26A428   |
| MacBook Pro 14" | Mac17,9        | M5 Pro   | J714sAP      | 0x08     | 26.3.1        | 25D2128  |
| MacBook Pro 16" | Mac17,8        | M5 Pro   | J716sAP      | 0x0C     | 26.3.1        | 25D2128  |
| Mac Studio      | Mac17,14       | M5 Max   | J775cAP      | 0x10     | 27.0          | 26A428   |
| MacBook Pro 14" | Mac17,7        | M5 Max   | J714cAP      | 0x0A     | 26.3.1        | 25D2128  |
| MacBook Pro 16" | Mac17,6        | M5 Max   | J716cAP      | 0x0E     | 26.3.1        | 25D2128  |
| Mac Studio      | Mac17,15       | M5 Ultra | J775dAP      | 0x12     | 27.0          | 26A428   |

### Build

```Bash
$ configure.sh # Only needed once.
$ build.sh
```

### Setup

```Bash
$ setup.sh <Mac ID> <macOS version> <IPSW file>
```

### Boot

```Bash
$ boot.sh <Mac ID> <macOS version> <firmware/DeviceID__BuildID>
```

### Example

Assume that we wish to boot macOS 12.4 on an emulated MacBook Pro 13" (M2).

```Bash
$ setup.sh Mac14,2 12.4 UniversalMac_12.4_21F2081_Restore.ipsw
$ boot.sh Mac14,2 12.4 firmware/21F2081__Mac14,2/
```

