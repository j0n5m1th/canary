# src/firmware_version.c as a dev (CANARY_RELEASE=0) and a release (=1) build sees it, with fixed
# version definitions.
foreach(release 0 1)
  set(name test_firmware_version)
  if (release)
    set(name test_firmware_version_release)
  endif()
  canary_add_test(${name} SOURCES test_firmware_version.cpp ${SRC}/firmware_version.c
                  DEFINES CANARY_RELEASE=${release} CANARY_FIRMWARE_VERSION="1.2.3"
                  CANARY_GIT_SHA="abc1234" CANARY_RELEASE_EPOCH=7u)
endforeach()
