set -e

stra_path=$1

fail_count=0
total_count=0

emitResult() {
  if [ $3 -ne $2 ]; then
    echo -e "\e[0;31mFail '$1'\e[0m"
    ((fail_count++))
  else
    echo -e "\e[0;32mSuccess '$1'\e[0m"
  fi
}

checkSuccess() {
  ((total_count++))
  "$stra_path" tests/$1.stra --output build_test/test.out --run >/dev/null 2>&1
  emitResult $1 0 $?
}

checkFail() {
  ((total_count++))
  "$stra_path" tests/$1.stra --output build_test/test.out --run |& grep -qv -f tests/$1.expected
  emitResult $1 1 $?
}

# Build stra
mkdir build_test
if [[ -z "$stra_path" ]]; then
  cd build_test
  cmake -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON ..
  make -j$(nproc)
  cd ..
  stra_path="build_test/stra"
fi
set +e

# Run tests
checkSuccess if
checkSuccess for
checkSuccess switch
checkSuccess defer
checkSuccess function
checkSuccess struct
checkSuccess enum
checkSuccess union
checkSuccess namespace
checkSuccess pointer
checkSuccess slice
checkSuccess null
checkSuccess const
checkSuccess int_cast
checkSuccess float_cast
checkSuccess slice_cast
checkSuccess struct_self_pointer
checkSuccess typeid
checkSuccess nested_lookup

checkSuccess linking/import
checkSuccess linking/link_name
checkSuccess linking/mutual

checkSuccess comptime/sizeof
checkSuccess comptime/alignof
checkSuccess comptime/comptime
checkSuccess comptime/builtin_global
checkSuccess comptime/recursion
checkSuccess comptime/generated_type

checkFail fail/math_mismatched_types
checkFail fail/comptime_fn_from_runtime
checkFail fail/index_non_slice

# Cleanup
set -e
rm -r build_test

# Print result
if [ $fail_count -ne 0 ]; then
  echo -e "\e[0;31m$fail_count/$total_count Test(s) failed\e[0m"
  exit $fail_count
fi

exit 0
