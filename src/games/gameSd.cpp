#if defined(MOKA_GAMEBOY)

#include "gameSd.hpp"
#include "devices/boardPins.hpp"
#include "logic/brewLog.hpp"

#if defined(BOARD_SD_MMC)
#include <SD_MMC.h>
#elif defined(BOARD_SD_SPI)
#include <SPI.h>
#include <SD.h>
#define SD_SPI_HZ 20000000
static SPIClass sdSpi(HSPI);
#else
#error "The games need a board with an SD card slot (BOARD_SD_MMC or BOARD_SD_SPI in boardPins.hpp)"
#endif

fs::FS *gameSdBegin(const char *mountPoint) {
  brewLogReleaseCard();   // the brew log may have the card mounted
#if defined(BOARD_SD_MMC)
  SD_MMC.setPins(SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0);
  // 1-bit mode, no formatting.
  if (SD_MMC.begin(mountPoint, true, false)) return &SD_MMC;
#else
  sdSpi.begin(SD_SPI_SCK, SD_SPI_MISO, SD_SPI_MOSI, SD_SPI_CS);
  if (SD.begin(SD_SPI_CS, sdSpi, SD_SPI_HZ, mountPoint)) return &SD;
  sdSpi.end();
#endif
  return nullptr;
}

void gameSdEnd() {
#if defined(BOARD_SD_MMC)
  SD_MMC.end();
#else
  SD.end();
#endif
}

#endif // MOKA_GAMEBOY
