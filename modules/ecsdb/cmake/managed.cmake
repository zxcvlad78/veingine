# Explicit SDK, no automatic downloads, packages or global SDK state.
function(veingine_build_managed target project assembly output bindings)
    set(binary "${output}/${assembly}.dll")
    set(config "${output}/${assembly}.runtimeconfig.json")
    add_custom_command(OUTPUT "${binary}" "${config}"
        COMMAND "${VEINGINE_DOTNET_EXECUTABLE}" build "${project}" --configuration Release
            --output "${output}" --configfile "${bindings}/NuGet.Config"
            "-p:BaseIntermediateOutputPath=${output}/obj/" "-p:UseSharedCompilation=false" -m:1
        DEPENDS "${project}" ${ARGN} "${bindings}/NativeAbi.cs" "${bindings}/NuGet.Config" VERBATIM)
    add_custom_target(${target} DEPENDS "${binary}" "${config}")
endfunction()
