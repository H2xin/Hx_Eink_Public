SET(src_dirs
		LED
		EINK
		NVS)

SET(include_dirs
		LED
		EINK
		NVS)

SET(requires
		esp_driver_gpio
		esp_driver_spi
		esp_common
		freertos
		nvs_flash
		log)

IDF_COMPONENT_REGISTER(SRC_DIRS ${src_dirs}
					 INCLUDE_DIRS ${include_dirs}
					 REQUIRES ${requires})

