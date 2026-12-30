# Make rules for build_test_game.sh; run from the patched source copy.
# Variables come from the script: OBJ, HARNESS, BIN, SOURCES.

CXX ?= g++
CXXFLAGS := -std=c++17 -w -O1 -DNDEBUG -DRELEASE_MODE -MMD -MP \
	-ISource/Geist -ISource -IThirdParty/nlohmann -IThirdParty/raylib/include \
	-IThirdParty/raylib/external/include -IThirdParty/lua/src

OBJS := $(patsubst %.cpp,$(OBJ)/%.o,$(subst /,_,$(SOURCES)))
OBJS += $(OBJ)/harness.o

WRAP := -Wl,--wrap=GetTime,--wrap=GetFrameTime,--wrap=SetTargetFPS,--wrap=EndDrawing,--wrap=IsMouseButtonDown,--wrap=IsKeyDown,--wrap=GetMousePosition,--wrap=GetMouseX,--wrap=GetMouseY
# Set GL=/path/to/libGL.so.1 where the libGL.so development link is missing.
GL ?= -lGL
LIBS := ThirdParty/lua/src/liblua.a ThirdParty/raylib/lib/libraylib.a $(GL) -lm -lpthread -ldl

$(BIN): $(OBJS)
	$(CXX) $(OBJS) $(LIBS) $(WRAP) -o $@

# Source/Foo/Bar.cpp -> $(OBJ)/Source_Foo_Bar.o
define compile_rule
$(OBJ)/$(subst /,_,$(1:.cpp=.o)): $(1)
	$$(CXX) $$(CXXFLAGS) -c $$< -o $$@
endef
$(foreach src,$(SOURCES),$(eval $(call compile_rule,$(src))))

$(OBJ)/harness.o: $(HARNESS)
	$(CXX) $(CXXFLAGS) -c $< -o $@

-include $(OBJS:.o=.d)
