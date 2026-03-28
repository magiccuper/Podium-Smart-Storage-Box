idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES RFIC sdlog fatfs sdmmc driver sd_card)
