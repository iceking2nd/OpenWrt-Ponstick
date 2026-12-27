obj-y := saturn.o
obj-y += net.o
ifdef CONFIG_SATURN_BL33
obj-y += env.o httpd.o
else
obj-y += return.o
endif
obj-y += flash.o boot.o
