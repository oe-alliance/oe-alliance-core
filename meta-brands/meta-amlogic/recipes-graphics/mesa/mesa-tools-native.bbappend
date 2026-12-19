# amlgx builds Mesa with Panfrost (Mali-T820 of the S912), whose precompiled CL shaders need
# mesa_clc and the precomp compiler of mesa-tools-native. openATV opts out of opengl, and the
# native recipe checks the features as Mesa does: drop the check as meta-oe's mesa.bbappend
# does for the target. The tools need no GL of the build host.
ANY_OF_DISTRO_FEATURES = ""
