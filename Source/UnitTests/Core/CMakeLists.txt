add_dolphin_test(MMIOTest MMIOTest.cpp)
add_dolphin_test(PageFaultTest PageFaultTest.cpp)
add_dolphin_test(CoreTimingTest CoreTimingTest.cpp)
add_dolphin_test(GeckoCodeConfigTest GeckoCodeConfigTest.cpp)
add_dolphin_test(PatchAllowlistTest PatchAllowlistTest.cpp)
add_dolphin_test(ManagedLaunchSchemaTest ManagedLaunchSchemaTest.cpp)
add_dolphin_test(BrawlbackSaveImportTest BrawlbackSaveImportTest.cpp)
add_dolphin_test(BrawlControllerProfileTest BrawlControllerProfileTest.cpp)
add_dolphin_test(GCAdapterPortTest GCAdapterPortTest.cpp)
add_dolphin_test(GameFileTest GameFileTest.cpp)
add_dolphin_test(InputRunProfileTest InputRunProfileTest.cpp)
add_dolphin_test(ManagedSaveRejectionTest ManagedSaveRejectionTest.cpp)
add_dolphin_test(NetPlayConfigLayerTest NetPlayConfigLayerTest.cpp)
add_dolphin_test(NetPlayMappingTest NetPlayMappingTest.cpp)
add_dolphin_test(ReplayControlsTest ReplayControlsTest.cpp)
add_dolphin_test(SessionSettingsTest SessionSettingsTest.cpp)
add_dolphin_test(WiimoteScanTest WiimoteScanTest.cpp)

add_dolphin_test(DSPAcceleratorTest DSP/DSPAcceleratorTest.cpp)
add_dolphin_test(DSPAssemblyTest
  DSP/DSPAssemblyTest.cpp
  DSP/DSPTestBinary.cpp
  DSP/DSPTestText.cpp
  DSP/HermesBinary.cpp
  DSP/HermesText.cpp
)

add_dolphin_test(ESFormatsTest IOS/ES/FormatsTest.cpp)

add_dolphin_test(FileSystemTest IOS/FS/FileSystemTest.cpp)

add_dolphin_test(SDIOSlot0Test IOS/SDIO/SDIOSlot0Test.cpp)

add_dolphin_test(SkylandersTest IOS/USB/SkylandersTest.cpp)

if(_M_X86_64)
  add_dolphin_test(PowerPCTest
    PowerPC/DivUtilsTest.cpp
    PowerPC/PageTableHostMappingTest.cpp
    PowerPC/Jit64Common/ConvertDoubleToSingle.cpp
    PowerPC/Jit64Common/Fres.cpp
    PowerPC/Jit64Common/Frsqrte.cpp
  )
elseif(_M_ARM_64)
  add_dolphin_test(PowerPCTest
    PowerPC/DivUtilsTest.cpp
    PowerPC/PageTableHostMappingTest.cpp
    PowerPC/JitArm64/ConvertSingleDouble.cpp
    PowerPC/JitArm64/FPRF.cpp
    PowerPC/JitArm64/Fres.cpp
    PowerPC/JitArm64/Frsqrte.cpp
    PowerPC/JitArm64/MovI2R.cpp
  )
else()
  add_dolphin_test(PowerPCTest
    PowerPC/DivUtilsTest.cpp
    PowerPC/PageTableHostMappingTest.cpp
  )
endif()

target_sources(PowerPCTest PRIVATE
  PowerPC/TestValues.h
  StubJit.h
)
