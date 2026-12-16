ARCH:=mipsel
CPU_TYPE:=mips1
SUBTARGET:=saturn
BOARDNAME:=Saturn SFP+ (CA8271S)

define Target/Description
	Build OpenWrt userland images for Cortina Access Saturn (CA8271S / Nokia XS-010S-Q)
	running on the stock Linux 4.14.172 kernel and Cortina SDK drivers.
endef
