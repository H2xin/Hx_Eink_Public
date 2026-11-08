SET(src_dirs
		EINK_TASK)

SET(include_dirs
		SYS
		EINK_TASK)

SET(requires
		BSP
		freertos)

IDF_COMPONENT_REGISTER(SRC_DIRS ${src_dirs}
					 INCLUDE_DIRS ${include_dirs}
					 REQUIRES ${requires}
					 EMBED_FILES "${PROJECT_DIR}/image/color_test_landscape.raw"
								"${PROJECT_DIR}/image/kame_house_landscape.raw")
