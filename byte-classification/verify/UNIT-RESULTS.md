# LLVM unit test comparison

LLVM main revision d79044f545fd was the source baseline. Both runs used
the same GoogleTest sources and suite configuration. The validation build
reused a packaged LLVM 24 snapshot and linked the updated main objects into
each shared library. Target suites that needed a consistent static backend
link used the same upstream or patched overrides. Suite totals include
CMake executable targets only.

The suite table shows tests passed / skipped / failed. A build failure has
no test count. A targeted rerun recovered the empty-environment Support
test with the correct RUNPATH. The recovered pass is included in the totals.

| Build | Suites passed | Suite build failures | Suite run failures | Pending suites | Tests passed | Skipped | Failed |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| upstream | 88 | 0 | 1 | 0 | 13,214 | 18 | 5 |
| patched | 88 | 0 | 1 | 0 | 13,214 | 18 | 5 |

The builds had the same outcomes in all attempted suites.

| Suite | Upstream | Patched | Notes |
| --- | ---: | ---: | --- |
| AArch64Tests | 107 / 0 / 0 | 107 / 0 / 0 | Canonical static link with the upstream or patched overrides. |
| ABITests | 191 / 0 / 0 | 191 / 0 / 0 |  |
| ADTTests | 2,262 / 0 / 0 | 2,262 / 0 / 0 |  |
| AMDGPUMCTests | 5 / 0 / 0 | 5 / 0 / 0 |  |
| AMDGPUTests | 41 / 0 / 0 | 41 / 0 / 0 | Canonical static link with the upstream or patched overrides. |
| ARMTests | 11 / 0 / 0 | 11 / 0 / 0 |  |
| AnalysisTests | 723 / 0 / 0 | 723 / 0 / 0 |  |
| AsmParserTests | 10 / 0 / 0 | 10 / 0 / 0 |  |
| BinaryFormatTests | 363 / 0 / 0 | 363 / 0 / 0 |  |
| BitcodeTests | 13 / 0 / 0 | 13 / 0 / 0 |  |
| BitstreamTests | 18 / 0 / 0 | 18 / 0 / 0 |  |
| CASTests | 81 / 0 / 0 | 81 / 0 / 0 |  |
| CFIVerifyTests | 50 / 0 / 0 | 50 / 0 / 0 |  |
| CGDataTests | 23 / 0 / 0 | 23 / 0 / 0 |  |
| CodeGenTests | 379 / 0 / 0 | 379 / 0 / 0 |  |
| CommandLineInitTests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| CoroTests | 3 / 0 / 0 | 3 / 0 / 0 |  |
| DWARFLinkerParallelTests | 25 / 0 / 0 | 25 / 0 / 0 |  |
| DebugInfoBTFTests | 30 / 0 / 0 | 30 / 0 / 0 |  |
| DebugInfoCodeViewTests | 59 / 0 / 0 | 59 / 0 / 0 |  |
| DebugInfoDWARFTests | 399 / 0 / 0 | 399 / 0 / 0 |  |
| DebugInfoGSYMTests | 134 / 0 / 0 | 134 / 0 / 0 |  |
| DebugInfoLogicalViewTests | 20 / 0 / 0 | 20 / 0 / 0 |  |
| DebugInfoMSFTests | 43 / 0 / 0 | 43 / 0 / 0 |  |
| DebugInfoPDBTests | 34 / 0 / 0 | 34 / 0 / 0 |  |
| DebugInfoSymbolizerTests | 4 / 0 / 0 | 4 / 0 / 0 |  |
| DebuginfodTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| DemangleTests | 91 / 0 / 0 | 91 / 0 / 0 |  |
| DirectXTests | 19 / 0 / 0 | 19 / 0 / 0 |  |
| DsymutilTests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| DynamicLibraryTests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| ExecutionEngineTests | 5 / 0 / 0 | 5 / 0 / 0 |  |
| FileCheckTests | 101 / 0 / 0 | 101 / 0 / 0 |  |
| FuzzMutateTests | 54 / 0 / 0 | 54 / 0 / 0 |  |
| GlobalISelTests | 274 / 0 / 0 | 274 / 0 / 0 |  |
| HTTPTests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| HexagonTests | 5 / 0 / 0 | 5 / 0 / 0 |  |
| IPOTests | 24 / 0 / 0 | 24 / 0 / 0 |  |
| IRTests | 957 / 0 / 0 | 957 / 0 / 0 |  |
| InstrumentationTests | 7 / 0 / 0 | 7 / 0 / 0 |  |
| InterfaceStubTests | 12 / 0 / 0 | 12 / 0 / 0 |  |
| JITLinkTests | 76 / 0 / 0 | 76 / 0 / 0 |  |
| LLVMExegesisTests | 140 / 0 / 0 | 140 / 0 / 0 | Canonical static link with the upstream or patched overrides. |
| LLVMFrontendTests | 1,623 / 0 / 0 | 1,623 / 0 / 0 |  |
| LLVMMCATests | 4 / 0 / 0 | 4 / 0 / 0 |  |
| LLVMProfdataTests | 4 / 0 / 0 | 4 / 0 / 0 |  |
| LLVMProfgenTests | 3 / 0 / 0 | 3 / 0 / 0 |  |
| LLVMSupportLSPTests | 10 / 0 / 0 | 10 / 0 / 0 |  |
| LLVMToolSessionTests | 9 / 0 / 0 | 9 / 0 / 0 |  |
| LineEditorTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| LinkerTests | 9 / 0 / 0 | 9 / 0 / 0 |  |
| LoongArchMCTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| LoongArchTests | 18 / 0 / 0 | 18 / 0 / 0 |  |
| MCJITTests | 42 / 0 / 0 | 42 / 0 / 0 |  |
| MCTests | 50 / 0 / 0 | 50 / 0 / 0 |  |
| MIRTests | 11 / 0 / 0 | 11 / 0 / 0 |  |
| MITests | 41 / 0 / 0 | 41 / 0 / 0 |  |
| ObjCopyTests | 15 / 0 / 0 | 15 / 0 / 0 |  |
| ObjectTests | 177 / 0 / 0 | 177 / 0 / 0 |  |
| ObjectYAMLTests | 39 / 0 / 0 | 39 / 0 / 0 |  |
| OptionTests | 37 / 0 / 0 | 37 / 0 / 0 |  |
| OrcJITTests | 420 / 1 / 0 | 420 / 1 / 0 |  |
| PassesBindingsTests | 3 / 0 / 0 | 3 / 0 / 0 |  |
| PluginsTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| PowerPCTests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| ProfileDataTests | 287 / 0 / 0 | 287 / 0 / 0 |  |
| RISCVTests | 34 / 0 / 0 | 34 / 0 / 0 | Canonical static link with the upstream or patched overrides. |
| RemarksTests | 52 / 0 / 0 | 52 / 0 / 0 |  |
| SPIRVTests | 59 / 0 / 0 | 59 / 0 / 0 | Canonical static link with the upstream or patched overrides. |
| SandboxIRTests | 161 / 0 / 0 | 161 / 0 / 0 |  |
| SandboxVectorizerTests | 120 / 0 / 0 | 120 / 0 / 0 |  |
| ScalarTests | 11 / 0 / 0 | 11 / 0 / 0 |  |
| SupportTests | 1,854 / 13 / 5 | 1,854 / 13 / 5 | Empty-environment subprocess test passed on a relinked test executable. Five socket cases failed with Operation not permitted in both builds. |
| SystemZMCTests | 31 / 0 / 0 | 31 / 0 / 0 |  |
| TableGenTests | 17 / 0 / 0 | 17 / 0 / 0 |  |
| TargetMachineCTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| TargetParserTests | 749 / 4 / 0 | 749 / 4 / 0 |  |
| TelemetryTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| TestingADTTests | 9 / 0 / 0 | 9 / 0 / 0 |  |
| TestingAnnotationTests | 10 / 0 / 0 | 10 / 0 / 0 |  |
| TestingSupportTests | 3 / 0 / 0 | 3 / 0 / 0 |  |
| TextAPITests | 135 / 0 / 0 | 135 / 0 / 0 |  |
| UtilsTests | 199 / 0 / 0 | 199 / 0 / 0 |  |
| VETests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| VectorizeTests | 81 / 0 / 0 | 81 / 0 / 0 |  |
| WebAssemblyTests | 2 / 0 / 0 | 2 / 0 / 0 |  |
| X86MCTests | 1 / 0 / 0 | 1 / 0 / 0 |  |
| X86Tests | 7 / 0 / 0 | 7 / 0 / 0 |  |
| XRayTests | 66 / 0 / 0 | 66 / 0 / 0 |  |

## Environment-limited tests

These Support socket tests reported Operation not permitted in both builds.

- raw_socket_streamTest.CLIENT_TO_SERVER_AND_SERVER_TO_CLIENT
- raw_socket_streamTest.READ_WITH_TIMEOUT
- raw_socket_streamTest.ACCEPT_WITH_TIMEOUT
- raw_socket_streamTest.CONNECT_FAILURE_RETURNS_ERROR
- raw_socket_streamTest.ACCEPT_WITH_SHUTDOWN

## Build and test setup recoveries

- Retried memory-sensitive unit test compilation without the precompiled header.
- Built the two AnalysisTests plugin modules and re-ran the full suite.
- Used static GoogleTest archives so CodeGenTests could provide its own main.
- Linked libcurl for DebuginfodTests.
- Restored the Mach-O input expected by DsymutilTests.
- Used CMake's input-directory map for DebugInfoPDBTests and DebugInfoLogicalViewTests.
- Aligned ObjectYAMLTests with the package version in the installed LLVM headers.
- Linked the VE and LoongArch target archives as consistent groups.
- Used static linking for RISC-V, SPIR-V, AArch64, AMDGPU, and LLVMExegesisTests.
- Relinked the Support process test with a per-build RUNPATH.
