# Include the .mk file of every package in this external tree.
include $(sort $(wildcard $(BR2_EXTERNAL_EDGE_PATH)/package/*/*.mk))
