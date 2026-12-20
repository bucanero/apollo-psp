# Changelog

All notable changes to the `apollo-psp` project will be documented in this file. This project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]()

## [v2.5.0](https://github.com/bucanero/apollo-psp/releases/tag/v2.5.0) - 2026-12-25

### Added

* PS1 Virtual Memory Cards: apply cheat codes to saves stored on VMC images
  - Save patches (`.savepatch`) are loaded for PS1 saves inside the memory card
  - Hex Editor support for PS1 saves inside the memory card
  - Codes that target a different save of the same game are disabled
* Online Database and FTP backups: press `SELECT` to filter the list by platform (All, PSP, PS1).
* Footer help shows the `SELECT` button on save lists
  - `SELECT` selects saves on the USB, HDD and Virtual Memory Card lists, and filters the Online Database
* LAN Save Sharing (Network Tools): copy saves between Apollo apps on the same network (PS2, PS3, PS4, PSP, Vita and Dreamcast)
  - "LAN Save Sharing: Start host mode" shares this system's PSP saves, and the PS1 saves in its virtual memory cards, with the other Apollo apps, and shows the host's IP address
  - "LAN Save Sharing: Connect to a host" finds the hosts on the network, and lists the host's PSP and PS1 saves to download, like the Online Database
* Apollo Patch Engine v3.0.2
  - MGS Peace Walker decryption support for PSP saves.
  - Fletcher-16 and Fletcher-32 checksums.
  - New `[SW:]`, `[BSD:]`, `[LE:]` and `[BE:]` title prefixes, which can be combined.
  - Save Wizard lines inside BSD scripts.
  - Fix Several BSD byte-order bugs.
  - Fix MicroPython `struct.pack_into` bug on 32-bit targets.
  - Parser fixes for tabs and for unreadable `set pointer` arguments.
  - Fix BSD `xor()` and `set [var]:` writing values with their bytes reversed.
  - Python: `int.from_bytes()` and `int.to_bytes()` support the `'big'` byte order, and `from_bytes()` reads values larger than 64 bits.
  - Fix MicroPython slices with very large bounds, `int.to_bytes()` with length `0`, and `zlib` running out of memory on large data.
  - Files that fail to write (e.g. a full drive) are reported as an error, instead of a success.

### Fixed

* PS1 Virtual Memory Cards: saves couldn't be selected, so "Export selected Saves" exported nothing
* Centered text with button icons, such as the footer help, was shifted to the right
* Fixed a bug when reloading a virtual memcard after an update
* Virtual Memory Cards: an error is shown if the memory card can't be saved, and the changes are kept so leaving the save again retries
* Disabled cheat codes could still be toggled on
* Hex Editor: opening an empty file is refused, instead of showing an editor with nothing to edit
* Fixed minor PS1 memcard issues
  - Truncated or malformed save files are rejected on import, instead of reading past the end of the file
  - `.PSV` imports check the save signature (a bad or missing signature is logged, and the save is still imported)
  - Exported `.PSV` files could carry garbage in the save filename field
* PS1 Classics: the PS1 save patches are only offered on the memory card entries, where they apply
* FTP and Online Database URLs are shown on screen without the user name and password

### Misc

* Text is drawn from a single font texture (atlas), for faster screen updates
* Add missing translation strings (`Open`, `Filter`, `Apply Changes`, LAN Save Sharing, `Upload all Saves to FTP`)

---

## [v2.3.2](https://github.com/bucanero/apollo-psp/releases/tag/v2.3.2) - 2026-05-12

### Added

* Bulk FTP upload support for PSP saves
  - Upload multiple saves to FTP server in a single operation
* Localization support
  - New languages: Chinese (Simplified), Chinese (Traditional), French, German, Korean, Russian.
* Apollo Patch Engine v2.0.4
  - Add `des3_ecb`, `hmac_sha256` support
  - Fix `offzip` decompression bug

---

## [v2.3.0](https://github.com/bucanero/apollo-psp/releases/tag/v2.3.0) - 2026-02-22

### Added

* Apollo Patch Engine v2.0.2
* Add Python scripting support
  - Run custom Python scripts on the console (for save-game editing)
  - Add `apollo` module for Python scripts to interact with Apollo's features
* Add Hex Search option to Hex Editor

---

## [v2.0.4](https://github.com/bucanero/apollo-psp/releases/tag/v2.0.4) - 2025-11-09

### Added

* Localization support
  - Auto-detect system language setting
  - Languages: English, Italian, Japanese, Portuguese, Spanish
* Show save details window for items in Online DB (`Triangle` button)

### Misc

* Updated Apollo Patch Engine to v1.4.0
  - Update custom mod tags
  - Support multiple mod options per line
  - Add AES CTR, Blowfish CBC encryption
  - Add DBZ Xenoverse 2 custom checksum

---

## [v2.0.0](https://github.com/bucanero/apollo-psp/releases/tag/v2.0.0) - 2025-07-12

### Added

* FTP Server support (Saves Cloud Backup)
  - Zip, Upload, and backup saves to a user-defined FTP server
  - List, Download, and restore saves from a user-defined FTP server
  - Backup PSP and PS1 saves
* Delete PSP save-games
* Auto-detect system Account-ID value
* Settings Menu:
  - Added `FTP Server URL` option
  - Persistent `Debug log` option

### Fixed

* Fix `.PSV` header when exporting PS1 saves
* Fix network dialog bug when NetconfInitStart fails

### Misc

* Updated [Apollo Patch Engine](https://github.com/bucanero/apollo-lib) to v1.3.0
  - Fix SW code skip search bug
  - Add `djb2` hash function
  - Add tag support for user-selected options on `.savepatch` files
    - E.g., `{ZZ}val=name;03E7=999 gold;...;270F=9999 gold{/ZZ}`
    - Support for SaveWizard and BSD codes with multiple options

---

## [v1.3.2](https://github.com/bucanero/apollo-psp/releases/tag/v1.3.2) - 2024-07-20

### Added

* Delete PS1 saves from VMC images
* Sort saves by Type (PSP/PS1)
* Custom checksum support
  - InviZimals (UCES01241)

### Misc

* Updated Apollo Patch Engine to v1.1.0
  - Improve code parsing
  - Fix SW Code Type D issue with `CRLF` line breaks
  - Improve SW Code Type 3 (Subtype 3/7/B/F)
  - Improve SW Code Type 4 (Subtype 4/5/6/C/D/E)
  - Add AES CBC encryption command (`aes_cbc(key, iv)`)
  - Change `compress` and `decompress` command syntax
    + `decompress(offset, wbits)`
    + `compress(offset)`

---

## [v1.3.0](https://github.com/bucanero/apollo-psp/releases/tag/v1.3.0) - 2024-02-17

### Added

* Proper save resigning using KIRK engine CMD5
  - Uses unique per-console Fuse ID
  - Fixes save ownership in games like Gran Turismo
* Manage PS1 Virtual Memory Card images (VMC)
  - Supports `.VMP` and external formats (`.MCR`, `.VM1`, `.BIN`, `.VMC`, `.GME`, `.VGS`, `.SRM`, `.MCD`)
  - List, import, and export PS1 saves inside VMC images
  - Import - Supported formats: `.MCS`, `.PSV`, `.PSX`, `.PS1`, `.MCB`, `.PDA`
  - Export - Supported formats: `.MCS`, `.PSV`, `.PSX`
* New PSP cheat codes
  - Monster Hunter Freedom Unite (ULUS10391/ULES01213)
  - Monster Hunter Portable 2nd G (ULJM05500)
* Custom save decryption
  - Patapon 3 (UCUS98751/UCES01421)
  - Monster Hunter Freedom Unite (ULUS10391/ULES01213)
  - Monster Hunter Portable 2nd G (ULJM05500)
  - Monster Hunter Portable 3rd (ULJM05800)
* Custom checksum support
  - Monster Hunter Freedom Unite (ULUS10391/ULES01213)
  - Monster Hunter Portable 2nd G (ULJM05500)
  - Monster Hunter Portable 3rd (ULJM05800)

### Misc

* Updated Apollo Patch Engine to v0.7.0
  - Add `jhash`, `jenkins_oaat`, `lookup3_little2` hash functions
  - Add `camellia_ecb` encryption
  - Add Monster Hunter 2G/3rd PSP decryption
  - Add RGG Studio decryption (PS4)
  - Add Dead Rising checksum

---

## [v1.2.0](https://github.com/bucanero/apollo-psp/releases/tag/v1.2.0) - 2023-10-30

### Added

* Support `ef0` storage (PSP Go internal memory)
* Added AHX background music player
* Added on-screen keyboard
* Added URL Downloader (`Network Tools`)
* Auto-detect `X`/`O` button settings
* Compress `.ISO` files to `.CSO`
* Decompress `.CSO` files to `.ISO`
* Added Save-game Key database for PSP games
* New PSP cheat codes
  - Persona (ULUS10432)
* New PSP unlock patches
  - InviZimals: Shadow Zone (UCES01411, UCES01581, UCUS98760)
  - InviZimals: The Lost Tribes (UCES01525)
  - SOCOM: Fire Team Bravo 2 (UCUS98645)
* Custom checksum support
  - InviZimals: Shadow Zone (UCES01411, UCES01581, UCUS98760)
  - InviZimals: The Lost Tribes (UCES01525)

### Fixed

* Online DB: fixed file cache
* Simple Webserver: fixed folder links
* Fixed timestamp on debug logs

### Misc

* Updated `apollo-lib` (Patch Engine) to v0.5.5
  - Add host callbacks (username, lan mac, wlan mac, sys name, psid, account id)
  - Add `murmu3_32` hash function
  - Add MGS5 decryption PS3/PS4
  - Add Castlevania:LoS checksum
  - Add Rockstar checksum
  - Fix SaveWizard Code Type C
  - Fix `right()` on little-endian platforms

---

## [v1.0.0](https://github.com/bucanero/apollo-psp/releases/tag/v1.0.0) - 2023-04-30

### Added

* Hex Editor for save-data files
* Improved save-game Web Server (`Bulk Save Management`)
  - Backup and download saves as .Zip
* Network Tools
  - Simple local Web Server (full access to console memory stick)
* New PSP cheat codes
  - BlazBlue: Continuum Shift II
* Custom checksum support
  - BlazBlue: Continuum Shift II

---

## [v0.7.0](https://github.com/bucanero/apollo-psp/releases/tag/v0.7.0) - 2023-04-02

First public release.
