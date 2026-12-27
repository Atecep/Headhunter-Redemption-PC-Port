Headhunter: Redemption PC Port v0.8.0
Linux x86-64-v2, glibc 2.35 or newer

Extract the complete archive to a writable directory. Place your own supported
original Xbox disc image (.iso) in assets/ and run ./HeadhunterRedemption.
Keep the ISO available. First launch prepares the game offline. Leave the
compiler and lib directories in place. No developer tools are needed.

Later launches reuse userdata/guest/guest.so. Back up userdata/settings.toml
and userdata/hdd/ before upgrading. To regenerate local code, close the game
and remove only userdata/guest/. Logs are in userdata/logs/. RecompLauncher
keeps this profile in its managed data directory.

Requires a desktop session, system C++ runtime, zlib, Vulkan loader and
a working Vulkan GPU driver. See LICENSES/ for component notices, provenance
and ELF dependency requirements.
