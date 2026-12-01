################################################################################
#
# edge-gateway
#
################################################################################

# Built from the gateway/ directory of this repository (local source).
EDGE_GATEWAY_VERSION = 0.1.0
EDGE_GATEWAY_SITE = $(BR2_EXTERNAL_EDGE_PATH)/../../gateway
EDGE_GATEWAY_SITE_METHOD = local
EDGE_GATEWAY_LICENSE = Apache-2.0

# Do not copy the developer's host build output into the build directory.
EDGE_GATEWAY_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = --exclude target

# Local source skips Buildroot's crate vendoring, so fetch the locked crates first.
define EDGE_GATEWAY_FETCH_CRATES
	cd $(@D) && \
	$(TARGET_MAKE_ENV) $(PKG_CARGO_ENV) \
		cargo fetch --locked --manifest-path Cargo.toml
endef
EDGE_GATEWAY_PRE_BUILD_HOOKS += EDGE_GATEWAY_FETCH_CRATES

define EDGE_GATEWAY_INSTALL_DEFAULTS
	$(INSTALL) -D -m 0644 $(EDGE_GATEWAY_PKGDIR)/edge-gateway.default \
		$(TARGET_DIR)/etc/default/edge-gateway
endef
EDGE_GATEWAY_POST_INSTALL_TARGET_HOOKS += EDGE_GATEWAY_INSTALL_DEFAULTS

define EDGE_GATEWAY_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(EDGE_GATEWAY_PKGDIR)/S50edge-gateway \
		$(TARGET_DIR)/etc/init.d/S50edge-gateway
endef

$(eval $(cargo-package))
