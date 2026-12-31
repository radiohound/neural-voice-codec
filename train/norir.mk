include Makefile
norir: ; $(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) $(INCLUDES) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CFLAGS) $(CFLAGS) -I dnn ../train/dump_data_norir.c $(filter-out dnn/dump_data.$(OBJEXT),$(dump_data_OBJECTS)) $(dump_data_LDADD) $(LIBS) -o ../train/dump_data_norir
