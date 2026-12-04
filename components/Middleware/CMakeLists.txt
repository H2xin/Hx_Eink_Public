SET(src_dirs
		EINK_TASK
		Sensor)

SET(include_dirs
		SYS
		EINK_TASK
		Sensor)

SET(requires
		BSP
		freertos
		log)

IDF_COMPONENT_REGISTER(SRC_DIRS ${src_dirs}
					 INCLUDE_DIRS ${include_dirs}
					 REQUIRES ${requires})
