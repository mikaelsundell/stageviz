#!/bin/bash
##  Copyright 2022-present Contributors to the stageviz project.
##  SPDX-License-Identifier: BSD-3-Clause
##  https://github.com/mikaelsundell/stageviz

set -e

script_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
machine_arch=$(uname -m)
macos_version=$(sw_vers -productVersion)
major_version=$(echo "$macos_version" | cut -d '.' -f 1)
app_name="Stageviz"
project_version=$(sed -n \
    's/^[[:space:]]*set(project_long_version "\([^"]*\)")/\1/p' \
    "$script_dir/CMakeLists.txt" | head -n 1)

# signing
sign_code=OFF
developerid_identity=""

# globals
github=OFF
skip_build=OFF
build_type=""

# permissions
permission_app() {
    local bundle_path="$1"
    find "$bundle_path" -type f \( -name "*.dylib" -o -name "*.so" -o -name "*.bundle" -o -perm -111 \) | while read -r file; do
        echo "setting permissions for $file..."
        chmod o+r "$file"
    done
}

parse_args() {
    while [[ "$#" -gt 0 ]]; do
        case $1 in
            --target=*)
                major_version="${1#*=}"
                ;;
            --sign)
                sign_code=ON
                ;;
            --deploy|--github)
                github=ON
                ;;
            --no-build)
                skip_build=ON
                ;;
            *)
                build_type="$1"
                ;;
        esac
        shift
    done
}
parse_args "$@"

# target
if [ -z "$major_version" ]; then
    macos_version=$(sw_vers -productVersion)
    major_version=$(echo "$macos_version" | cut -d '.' -f 1)
fi
export MACOSX_DEPLOYMENT_TARGET=$major_version
export CMAKE_OSX_DEPLOYMENT_TARGET=$major_version

clear

if [ "$build_type" != "debug" ] && [ "$build_type" != "release" ] && [ "$build_type" != "all" ]; then
    echo "invalid build type: $build_type (use 'debug', 'release', or 'all')"
    exit 1
fi

if [ "$skip_build" == "ON" ]; then
    if [ "$github" != "ON" ]; then
        echo "--no-build requires --deploy or --github." >&2
        exit 1
    fi
    echo "Packaging existing $build_type build"
else
    echo "Building stageviz for $build_type"
fi
echo "---------------------------------"

if [ "$sign_code" == "ON" ]; then
    default_developerid_identity=${DEVELOPERID_IDENTITY:-}
    read -p "enter Developer ID certificate identity [$default_developerid_identity]: " input_developerid_identity
    developerid_identity=${input_developerid_identity:-$default_developerid_identity}

    if [[ ! "$developerid_identity" == *"Developer ID"* ]]; then
        echo "Developer ID certificate identity must contain 'Developer ID'."
    fi
    echo ""
fi

if [ "$skip_build" == "OFF" ]; then
    # check cmake
    if ! command -v cmake &> /dev/null; then
        echo "cmake not found in PATH, trying /Applications/CMake.app/Contents/bin"
        export PATH=$PATH:/Applications/CMake.app/Contents/bin
        if ! command -v cmake &> /dev/null; then
            echo "cmake could not be found, please make sure it's installed"
            exit 1
        fi
    fi

    # check version
    cmake_version=$(cmake --version | sed -n '1s/[^0-9]*\([0-9][0-9.]*\).*/\1/p')
    cmake_major=${cmake_version%%.*}
    cmake_remainder=${cmake_version#*.}
    cmake_minor=${cmake_remainder%%.*}
    if [ -z "$cmake_version" ] || [ "$cmake_major" -gt 3 ] \
        || { [ "$cmake_major" -eq 3 ] && [ "$cmake_minor" -ge 28 ]; }; then
        echo "cmake version is not compatible with Qt, must be before 3.28.0 for multi configuration"
        exit 1
    fi
fi

copy_xcode_framework() {
    local xcode_root="$1"
    local framework_name="$2"
    local bundle_path="$3"

    local src_framework="${xcode_root}/${framework_name}"
    local dst_framework_dir="${bundle_path}/Contents/Frameworks"
    local dst_framework="${dst_framework_dir}/${framework_name}"
    local framework_base="${framework_name%.framework}"

    if [ ! -d "$src_framework" ]; then
        echo "Xcode framework not found: $src_framework"
        return 1
    fi

    mkdir -p "$dst_framework_dir"
    rm -rf "$dst_framework"

    echo "Copy xcode framework:"
    echo "  from: $src_framework"
    echo "  to:   $dst_framework"

    local version_folder
    version_folder=$(ls -1 "$src_framework/Versions" | grep -E '^[0-9]+(\.[0-9]+)?$' | head -n 1)
    if [ -z "$version_folder" ]; then
        echo "Error: No versioned folder found in $src_framework/Versions"
        return 1
    fi

    local src_version="${src_framework}/Versions/${version_folder}"
    local dst_version="${dst_framework}/Versions/${version_folder}"

    mkdir -p "${dst_version}/Resources"

    cp "${src_version}/${framework_base}" "${dst_version}/"
    cp "${src_version}/Resources/Info.plist" "${dst_version}/Resources/"

    ln -sfn "${version_folder}" "${dst_framework}/Versions/Current"
    ln -sfn "Versions/Current/${framework_base}" "${dst_framework}/${framework_base}"
    ln -sfn "Versions/Current/Resources" "${dst_framework}/Resources"
}

copy_extra_libs() {
    local dst_dir="$1"
    shift

    mkdir -p "$dst_dir"

    local src_lib
    for src_lib in "$@"; do
        if [ ! -f "$src_lib" ]; then
            echo "Extra library not found: $src_lib"
            return 1
        fi

        local base
        base="$(basename "$src_lib")"

        echo "Copy extra library:"
        echo "  from: $src_lib"
        echo "  to:   $dst_dir/$base"

        cp -f "$src_lib" "$dst_dir/"
    done
}

build_stageviz() {
    local build_type="$1"

    if [ "$build_type" = "debug" ]; then
        export DYLD_IMAGE_SUFFIX=_debug
    else
        unset DYLD_IMAGE_SUFFIX
    fi

    export PATH=$PATH:/Applications/CMake.app/Contents/bin

    cd "$script_dir"

    local build_dir="$script_dir/build.$build_type"
    if [ -z "$THIRDPARTY_DIR" ]; then
        echo "THIRDPARTY_DIR is not set."
        echo "Please set THIRDPARTY_DIR to the root of your 3rdparty project."
        exit 1
    fi

    if [ ! -d "$THIRDPARTY_DIR" ]; then
        echo "THIRDPARTY_DIR does not point to a valid directory:"
        echo "  $THIRDPARTY_DIR"
        exit 1
    fi

    local prefix="$THIRDPARTY_DIR"

    local xcode_type
    xcode_type=$(echo "$build_type" | awk '{ print toupper(substr($0, 1, 1)) tolower(substr($0, 2)) }')

    local deploy_build=OFF
    if [ "$github" == "ON" ]; then
        deploy_build=ON
    fi

    if [ "$skip_build" == "ON" ]; then
        if ! grep -Fxq 'DEPLOY_BUILD:BOOL=ON' "$build_dir/CMakeCache.txt" 2>/dev/null; then
            echo "No deployment build is configured in $build_dir. Build $build_type with --deploy first." >&2
            return 1
        fi
    else
        if [ -d "$build_dir" ]; then
            rm -rf "$build_dir"
        fi
        mkdir -p "$build_dir"
        cd "$build_dir"
        cmake .. \
            -DCMAKE_MODULE_PATH="$script_dir/modules" \
            -DCMAKE_PREFIX_PATH="$prefix" \
            -DDEPLOY_BUILD="$deploy_build" \
            -G Xcode
        cmake --build . --config "$xcode_type" --parallel
    fi

    if [ "$github" == "ON" ]; then
        local app_bundle="$build_dir/$xcode_type/${app_name}.app"
        local deploy_dir="$script_dir/deploy.$build_type"
        local build_date
        build_date=$(date +%y%m%d)
        local archive_file="$deploy_dir/${app_name}_${project_version}_${build_date}_${machine_arch}_${xcode_type}.zip"

        if [ -z "$project_version" ]; then
            echo "Could not extract project version from CMakeLists.txt"
            exit 1
        fi

        if [ ! -d "$app_bundle" ]; then
            echo "App bundle not found: $app_bundle" >&2
            return 1
        fi
        local staging_dir=""
        if [ "$skip_build" == "ON" ]; then
            staging_dir=$(mktemp -d "$build_dir/deploy-stage.XXXXXX")
            trap "$(printf 'rm -rf -- %q' "$staging_dir")" EXIT
            ditto "$app_bundle" "$staging_dir/$app_name.app"
            app_bundle="$staging_dir/$app_name.app"
        fi

        if [ -f "$archive_file" ]; then
            rm -f "$archive_file"
        fi

        local debug=""
        if [ "$build_type" = "debug" ]; then
            debug="-no-strip -verbose=1"
        fi

        echo "Run macdeployqt"
        "$prefix/bin/macdeployqt" "$app_bundle" ${debug}

        echo "Deploy QtTest framework"
        local qttest_framework="$prefix/lib/QtTest.framework"
        local qttest_framework_dst="$app_bundle/Contents/Frameworks/QtTest.framework"
        if [ -d "$qttest_framework" ]; then
            rm -rf "$qttest_framework_dst"
            cp -R "$qttest_framework" "$app_bundle/Contents/Frameworks/"
        else
            echo "QtTest.framework not found:"
            echo "  $qttest_framework"
            exit 1
        fi

        echo "Copy xcode Python framework"
        copy_xcode_framework \
            "/Applications/Xcode.app/Contents/Developer/Library/Frameworks" \
            "Python3.framework" \
            "$app_bundle"

        echo "Deploy extra runtime dylibs"
        copy_extra_libs \
            "$app_bundle/Contents/Frameworks" \
            "$prefix/lib/libshiboken6.abi3.6.10.dylib" \
            "$prefix/lib/libpyside6.abi3.6.10.dylib" \
            "$prefix/lib/libusd_usdSkel.dylib" \
            "$prefix/lib/libusd_usdSkelImaging.dylib" \
            "$prefix/lib/libusd_hdGp.dylib"

        # The Python extension may reference a major/minor alias while the
        # executable references the full version. Preserve all OCIO aliases.
        cp -fP "$prefix"/lib/libOpenColorIO*.dylib "$app_bundle/Contents/Frameworks/"

        echo "Deploy usd plugin info"
        local plugininfo="$prefix/lib/usd"
        local frameworks="$app_bundle/Contents/Frameworks"
        if [ -d "$plugininfo" ]; then
            echo "Copy usd plugin info to bundle $frameworks"
            rm -rf "$frameworks/usd"
            cp -R "$plugininfo" "$frameworks"
        else
            echo "Could not copy usd plugin info to Frameworks, will be skipped."
        fi

        echo "Deploy usd plugin"
        local plugin="$prefix/plugin/usd"
        local plugins_dir="$app_bundle/Contents/PlugIns"
        if [ -d "$plugin" ]; then
            echo "Copy usd plugin to bundle $plugins_dir"
            mkdir -p "$plugins_dir"
            rm -rf "$plugins_dir/usd"
            cp -R "$plugin" "$plugins_dir"
        else
            echo "Could not copy usd plugins to Contents/PlugIns, will be skipped."
        fi

        echo "Deploy python bindings"
        local site_packages_dst="$app_bundle/Contents/Frameworks/site-packages"
        mkdir -p "$site_packages_dst"

        local python_projects=(
            pxr
            PySide6
            shiboken6
            MaterialX
            OpenImageIO
            PyOpenColorIO
        )

        local python_search_roots=(
            "$prefix/site-packages"
            "$prefix/lib/python"
            "$prefix/lib/python3.9/site-packages"
            "$prefix/python/lib/python3.9/site-packages"
        )

        find_python_package() {
            local package_name="$1"
            local root
            for root in "${python_search_roots[@]}"; do
                if [ -d "$root/$package_name" ]; then
                    echo "$root/$package_name"
                    return 0
                fi
            done
            return 1
        }

        local package_name
        for package_name in "${python_projects[@]}"; do
            local package_src
            package_src="$(find_python_package "$package_name" || true)"

            if [ -n "$package_src" ] && [ -d "$package_src" ]; then
                local package_dst="$site_packages_dst/$package_name"

                echo "Copy python package '$package_name'"
                echo "  from: $package_src"
                echo "  to:   $package_dst"

                rm -rf "$package_dst"
                cp -R "$package_src" "$package_dst"
            else
                echo "Python package '$package_name' not found in known search roots, skipping."
            fi
        done

        echo "Set permissions"
        permission_app "$app_bundle"

        echo "Generate Finder associations from the packaged USD plugins"
        python3 "$script_dir/scripts/update_macos_document_types.py" \
            --formats-tool "$build_dir/$xcode_type/stageviz_usd_formats" \
            --bundle "$app_bundle" --configuration "$xcode_type" --deploy-build

        echo "Run final deploymac"
        deploymac_args=(
            --bundle "$app_bundle"
            --prefix "$prefix"
            -v
        )
        if [ "$sign_code" == "ON" ]; then
            deploymac_args+=(--sign)
        fi
        if [ -n "$developerid_identity" ]; then
            deploymac_args+=(--identity "$developerid_identity")
        fi
        "$script_dir/scripts/deploymac.sh" "${deploymac_args[@]}"

        echo "Prepare release directory: $deploy_dir"
        rm -rf "$deploy_dir"
        mkdir -p "$deploy_dir"

        local release_bundle="$deploy_dir/$(basename "$app_bundle")"
        echo "Copy release bundle: $release_bundle"
        ditto "$app_bundle" "$release_bundle"

        mkdir -p "$deploy_dir/support/prman"
        rsync -a --exclude='__pycache__' --exclude='*.pyc' \
            "$script_dir/support/fileformats" "$script_dir/support/python" "$deploy_dir/support/"
        cp "$script_dir/support/prman/README.md" "$script_dir/support/prman/prmanipr.py" \
            "$script_dir/support/prman/prmanattribs.py" "$deploy_dir/support/prman/"

        echo "Create zip archive: $archive_file"
        local staging_archive="$build_dir/$(basename "$archive_file")"
        ditto -c -k --sequesterRsrc "$deploy_dir" "$staging_archive"
        mv "$staging_archive" "$archive_file"
        if [ -n "$staging_dir" ]; then
            rm -rf -- "$staging_dir"
            trap - EXIT
        fi
    fi
}

if [ "$build_type" == "all" ]; then
    build_stageviz "debug"
    build_stageviz "release"
else
    build_stageviz "$build_type"
fi
