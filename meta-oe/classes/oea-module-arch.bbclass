python () {
    if bb.data.inherits_class('module-base', d) and d.getVar('MACHINEBUILD') != d.getVar('MACHINE'):
        d.setVar('PACKAGE_ARCH', '${MACHINEBUILD}')
}
