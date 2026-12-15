project(
    'kvm-dbus-monitor',
    'cpp',
    version: '1.0',
    license: 'GPLv2',
    default_options: ['cpp_std=c++23', 'werror=true'],
    meson_version: '>=1.1.1',
)

cpp = meson.get_compiler('cpp')

if get_option('dual_node').enabled()
    add_project_arguments('-DMULTI_HOST_DEFAULT_MODE', language: 'cpp')
    message('Dual Node support is enabled; AVR interface will be disabled')
else
    message('Dual Node support is disabled; AVR interface will be enabled')
endif

configure_file(
    input: 'conf/kvm-dbus-monitor.json',
    output: 'kvm-dbus-monitor.json',
    copy: true,
    install_dir: '/etc/',
    install: true,
)

#following config will be kept as (backup) for reset
configure_file(
    input: 'conf/kvm-dbus-monitor.json',
    output: 'kvm-dbus-monitor_default.json',
    copy: true,
    install_dir: '/etc/',
    install: true,
)

executable(
    'kvm-dbus-monitor',
    [
        'src/kvm_dbus-interface.cpp',
        'src/kvm_dbus-monitor.cpp',
        'src/kvm_dbus-utils.cpp',
        'src/kvm_dbus-main.cpp',
    ],
    include_directories: ['include'],
    dependencies: [
        dependency('phosphor-logging'),
        dependency('phosphor-dbus-interfaces'),
        dependency('sdbusplus'),
        dependency('threads'),
        dependency('boost'),
    ],
    link_args: ['-lcrypt', '-lstdc++fs'],
    cpp_args: [
        '-DBOOST_ALL_NO_LIB',
        '-DBOOST_SYSTEM_NO_DEPRECATED',
        '-DBOOST_ERROR_CODE_HEADER_ONLY',
    ],
    install: true,
)

fs = import('fs')
fs.copyfile(
    'kvm-dbus-monitor.service',
    install: true,
    install_dir: dependency('systemd').get_variable('systemdsystemunitdir'),
)

fs.copyfile(
    'kvm-dbus-monitor1.service',
    install: get_option('dual_node').enabled(),
    install_dir: dependency('systemd').get_variable('systemdsystemunitdir')
)

fs.copyfile(
    'conf/auto-video-trigger.service',
    install: not get_option('dual_node').enabled(),
    install_dir: dependency('systemd').get_variable('systemdsystemunitdir')
)

fs.copyfile(
    'conf/auto-video-trigger.timer',
    install: not get_option('dual_node').enabled(),
    install_dir: dependency('systemd').get_variable('systemdsystemunitdir')
)
