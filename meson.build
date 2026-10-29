project('synaTudor', ['c'],
    version: '1.0.0',
    meson_version: '>= 0.57.0'
)

INSTALL_DIR = '/sbin/tudor'

subdir('libtudor')
subdir('cli')
subdir('tudor-host')
subdir('tudor-host-launcher')
if get_option('LIBFPRINT_TOD')
    subdir('libfprint-tod')
endif
