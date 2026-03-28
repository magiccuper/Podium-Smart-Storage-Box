idf_component_register(SRCS "sdlog.c"
                       INCLUDE_DIRS "include"
                       REQUIRES fatfs sdmmc driver esp_driver_sdmmc)
