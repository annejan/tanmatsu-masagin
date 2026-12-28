# Upstream's player on the PC with the fixed clock of ref_glue.cpp. Upstream itself is not changed.
U := ../upstream
OD := $(firstword $(wildcard $(U)/obj/flags-*))
O := $(shell find $(OD) -name '*.o' | grep -v /test/)
CXX98 := -std=gnu++98 -fpermissive -fshort-wchar -fno-exceptions -fno-rtti -msse2 -O1 -w -DsCONFIG_RENDER_BLANK -DsCONFIG_BUILD_RELEASE
CXX98 += -I$(U)/src/altona/main -I$(U)/src/altona/main/base -I$(U)/src/libs -I$(U)/src/libs/msglib -I$(U)/src
../work/refplay: ref_glue.cpp $(O)
	g++ $(CXX98) -c ref_glue.cpp -o ../work/ref_glue.o
	g++ ../work/ref_glue.o $(O) -Wl,--wrap=_ZN8sMasagin5PaintEP9sViewport -Wl,--wrap=_Z8vkc_drawRK7VkcDraw -Wl,--wrap=_Z13vkc_end_framev -lSDL3 -lvulkan -lpthread -o $@
