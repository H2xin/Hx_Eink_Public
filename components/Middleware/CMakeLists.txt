SET(src_dirs
		EINK_TASK
		Power
		Sensor)

SET(include_dirs
		SYS
		EINK_TASK
		Power
		Sensor)

SET(requires
		BSP
		esp_hw_support
		esp_system
		freertos
		log)

IDF_COMPONENT_REGISTER(SRC_DIRS ${src_dirs}
					 INCLUDE_DIRS ${include_dirs}
					 REQUIRES ${requires})
