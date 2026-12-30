# Migrating to an unpacked filesystem

Target: Drakengard PAL RU, SLES-52322 1.01. Status: proposed.

**Goal:** The [native port](native-port-goal.md) loads assets by ID or path, independently of LSNs, CDVD, ISO9660, SIF, and `boot.elf`. A separate importer processes the original content. Each prepared file format defines its own sizes and offsets.

**Transition:** First determine whether the game’s loaders can be replaced before they issue sector requests. If all callers can migrate directly, skip the sector map and `disc_extra.bin`. Where dependencies remain uncertain, temporarily preserve names, sizes, logical sector numbers (LSNs), returned bytes, and game-visible errors. Keep the original ISO selectable in the legacy runner for comparison and rollback.

The first stage covers ISO9660 extraction. Investigate game archives, support for replacement assets of different sizes, and native renderer integration separately. Which assets reside inside archives and which requests the game issues directly by LSN remain open questions.

## 1. Record baseline behavior

- [ ] Audit `cdImage`, `IsoMedia`, and direct ISO opens in the runner, PS2Recomp, launcher, and installer. List every mandatory image and `boot.elf` check.
- [ ] Trace name lookups, file reads, and sector reads locally. Record the caller, path if known, offset, length, result, and checksum of the returned bytes. Map ranges to ISO9660 entries. Flag reads outside files, across file boundaries, and during movie streaming.
- [ ] Record the build revision, initial save copy, input, and comparison points: cold start, menu, chapter 3 load, mission transition, combat, movie, and return to menu. Use isolated save copies with sound disabled.

**Exit criterion:** All image access paths are documented and the same requests can be replayed against both sources.

## 2. Extract into a local installation

- [ ] Open the ISO read-only. Verify its size and SHA-256 against the version profile before extraction. Reuse directory parsing and name normalization from `native/runner/iso_media.cpp`.
- [ ] Stage `files/` in a temporary directory. If sector compatibility is required, also create a versioned `disc_index.json` and `disc_extra.bin` for remaining ranges. Record the game version, image identity, number of 2,048-byte sectors, and each file’s original name, normalized path, date, LSN, size, and checksum. Map byte ranges for sector reads.
- [ ] Preserve the exact contents of metadata sectors, directories, gaps, and padding in partially occupied sectors. Represent verified zero ranges in the index. Handle multiple names for a single extent. Reject ambiguous overlaps with a diagnostic. Never assume unknown bytes are zero.
- [ ] Check bounds, integer overflow, Windows and Linux name collisions, absolute paths, `..`, links, and escapes from the extraction root. Check available space first. Verify checksums and map coverage before activating the staged copy. Preserve the working installation on failure.
- [ ] For the legacy runner, verify the boot ELF against the original bytes and profile. `native/runner/main.cpp` currently extracts it at byte offset `287 × 2048`. Identify the matching directory entry and make `boot.elf` available without reopening the ISO.

**Exit criterion:** If sector compatibility is needed, a sequential read of the entire declared volume matches the corresponding ISO range byte for byte. Installation can safely resume or restart after interruption.

## 3. Connect the unpacked files to the legacy runner

- [ ] Retain the `find`, `readFile`, `readSectors`, and `sectors` contract in `native/runner/iso_media.{h,cpp}`. Select the source when opening the medium. Preserve how `find` treats `cdrom0:`, separators, case, and `;1`, and return the original metadata.
- [ ] Limit `readFile` to the logical file size. For `readSectors`, translate the LSN and count into a byte range and assemble it from files and residual ranges. A single request may cross several boundaries. Preserve byte order, short reads, and errors.
- [ ] Use the selected source consistently in `iop_boot.cpp`, `cdvd_rpc.cpp` (search, regular reads, streaming), `cdvd_device.cpp`, and `sif_transport.cpp` (separate `media` and `fileMedia` instances, descriptors, and deferred reads). Check direct access in the linked runtime. Preserve independent file positions, RPC completion order, and DMA ordering.
- [ ] Report corrupt data with the path or LSN range and the reason. In unpacked mode, never silently fetch missing bytes from the ISO.

**Exit criterion:** Replaying the stage 1 trace produces identical metadata, bytes, return codes, and completion order.

## 4. Update installation and startup

- [ ] Add source selection to the shared configuration and its readers. Keep existing ISO installations working and allow explicit rollback without deleting extracted files.
- [ ] Update the installer, `native/launcher/Verification.*`, `LauncherController.*`, `native/runner/main.cpp`, `verify_input.cpp`, and `iop_boot.cpp`. Verify the original ISO at installation and the extracted data at startup. Anchor verification in the trusted version profile. A locally editable index alone cannot establish authenticity.
- [ ] Test first launch, repair from a reselected ISO, upgrades, and kit creation. Keep the original image until the user removes it. Exclude game content, local indexes, traces, and saves from Git and public packages.

## 5. Accept unpacked mode in the transitional runner

- [ ] Cover nested paths, `;1`, empty files, partial sectors with nonzero padding, reads spanning multiple files, metadata sectors, end of volume, corrupt indexes, missing files, and interrupted installation with synthetic tests.
- [ ] On Windows and Linux, launch both the launcher and runner with the ISO unavailable. Verify through file access logs that neither opens it. Repeat stage 1 scenarios, including streamed video and save reload.
- [ ] Compare startup and mission load times, read counts, bytes read, and disk usage against the baseline. Measure cold and warm caches separately.
- [ ] Make unpacked mode the default only after the applicable volume checks, trace comparisons, and gameplay tests pass. On divergence, preserve the first failing request and reproduction steps. Roll back by explicitly selecting the ISO.

## 6. Remove sector addressing and ELF startup

- [ ] Identify request producers in archive loaders, resource tables, audio/video streaming, and scripts. Locate embedded LSNs and memory addresses. Convert them to asset references at import and verify that every reference resolves.
- [ ] Migrate consumers to the asset catalog, file ranges, and native task completions. Replace the ELF’s loading and initialization routines with native functions. Remove ISO and ELF presence checks from native startup.
- [ ] Build without `IsoMedia`, CDVD, or SIF. Remove the sector map, residual ranges, ISO, and ELF from the test installation. Verify installation from prepared data, launch, playthrough, saving, and repair on a clean machine. Retain native package integrity checks.

**First step:** Inventory ISO9660 entries and trace reads back to their callers. Use that evidence to decide which calls need a temporary sector adapter.
