SET(src_dirs
		KEY
		LED
		EINK
		NVS
		WIFI
		HTTP
		IMAGE
		ADC)

SET(include_dirs
		KEY
		LED
		EINK
		NVS
		WIFI
		HTTP
		IMAGE
		ADC)

SET(requires
		esp_driver_gpio
		esp_driver_ledc
		esp_driver_spi
		esp_wifi
		esp_event
		esp_netif
		esp_http_server
		esp_hw_support
		esp_partition
		esp_common
		esp_timer
		esp_adc
		freertos
		nvs_flash
		log)

IDF_COMPONENT_REGISTER(SRC_DIRS ${src_dirs}
					 INCLUDE_DIRS ${include_dirs}
					 REQUIRES ${requires}
					 EMBED_FILES "${CMAKE_CURRENT_LIST_DIR}/IMAGE/welcome.raw"
					 EMBED_TXTFILES "${PROJECT_DIR}/web/index.html"
									"${PROJECT_DIR}/web/image.js"
									"${PROJECT_DIR}/web/app.js")

