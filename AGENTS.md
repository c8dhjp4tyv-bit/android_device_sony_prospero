# AGENTS.md - device/sony/prospero

Read `README.md` first, and the skills in the `agents` repository.

- The loader passes the kernel command line and picks the slot. It supports boot
  image headers 0 to 2.
- amdgpu is built in and needs its firmware in the ramdisk, before `/vendor` is
  mounted. `ps5_vcn.bin` comes from `external/open-vcn`, not from AMD.
- The boot disk is a USB disk. vold and recovery must never offer it as storage.
- HALs and sepolicy come from `device/mainline/common` where it has them. Only
  add here what the PS5 needs on top.
- `media/` is an own Codec2 service, as Vulkan Video needs one that isn't limited
  to V4L2. Mesa hides Vulkan Video from every other process.
- mt7921e is loaded after boot, as its handshake fails earlier.
