set LIB_DIR=D:\Luciano\Numerico\libs
set PATH=%PATH%;%LIB_DIR%\swigwin-4.3.0
set PATH=%PATH%;%LIB_DIR%\OCCT_7.5.0\cmake
rem Set BUILD_PYTHON=ON in the environment before running this script to enable Python support.
if not defined BUILD_PYTHON set BUILD_PYTHON=OFF

cmake ..\WeldFormGUI -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=RELEASE ^
-DVTK_INCLUDE_DIR=%LIB_DIR%\vtk-9.3.1_install -DVTK_MODULE_ENABLE_VTK_IOOCCT=ON ^
-DCMAKE_PREFIX_PATH=%LIB_DIR%\OCCT\cmake ^
-DVTK_MODULE_ENABLE_VTK_IOOCCT=ON ^
-DOpenCASCADE_DIR=%LIB_DIR%\OCCT_7.5.0\occt-vc143-64\cmake ^
-DBUILD_PYTHON=%BUILD_PYTHON% ^
-DGMSH_DIR=%LIB_DIR%\gmsh-4.13.0_install
