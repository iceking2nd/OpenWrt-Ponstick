ARCH:=mipsel
CPU_TYPE:=mips1
SUBTARGET:=saturn
BOARDNAME:=Saturn SFP+ (CA8271S)

define Target/Description
	Build OpenWrt images for Cortina Access Saturn (CA8271S) SFP+ ONT sticks
	(Nokia XS-010S-Q, CIG XG-99S/XE-99S, FS XGS-ONU-25-20NI, ECIN EN-XGSFPP-OMAC,
	Hisense LTF7263/LTF7267-BH+, Raisecom HT801-XSFP/XGSFP, XGS800E, ZTE E910F)
	running native Linux 6.18.
endef
