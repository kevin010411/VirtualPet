  {
    const uint8_t high = spiReceive();
    const uint8_t low = spiReceive();
    if (count == 512) {
      // CRC16-CCITT, polynomial 0x1021, initial value zero, MSB first.
      uint16_t crc = 0;
      for (size_t i = 0; i < count; ++i) {
        const uint8_t x = (crc >> 8) ^ dst[i];
        const uint8_t t = x ^ (x >> 4);
        crc = (crc << 8) ^ (t << 12) ^ (t << 5) ^ t;
      }
      if (crc != ((high << 8) | low)) {
        sdError(SD_CARD_ERROR_READ_CRC);
        goto fail;
      }
    }
  }
