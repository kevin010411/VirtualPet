  if (count == 512) {
    const uint32_t start = HAL_GetTick();
    uint16_t crc = 0;
    // A received byte means the previous transmit register was drained.
    // Include the CRC bytes in the same bounded full-duplex exchange.
    while (!LL_SPI_IsActiveFlag_TXE(SPI1))
      if (HAL_GetTick() - start >= 10) petSpiFault();
    LL_SPI_TransmitData8(SPI1, 0xff);
    for (unsigned i = 0; i < 514; ++i) {
      while (!LL_SPI_IsActiveFlag_RXNE(SPI1))
        if (HAL_GetTick() - start >= 10) petSpiFault();
      const uint8_t value = LL_SPI_ReceiveData8(SPI1);
      if (i != 513) LL_SPI_TransmitData8(SPI1, 0xff);
      if (i < 512) *dst++ = value;
      const uint8_t x = (crc >> 8) ^ value;
      const uint8_t t = x ^ (x >> 4);
      crc = (crc << 8) ^ (t << 12) ^ (t << 5) ^ t;
    }
    while (LL_SPI_IsActiveFlag_BSY(SPI1))
      if (HAL_GetTick() - start >= 10) petSpiFault();
    if (crc) {
      sdError(SD_CARD_ERROR_READ_CRC);
      goto fail;
    }
    m_status = 0;
    return true;
  }
