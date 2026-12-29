kcmutils_add_qml_kcm(kcm_virtualizacao SOURCES module.cpp module.h)
target_link_libraries(kcm_virtualizacao PRIVATE kvirt-analysis Qt6::QuickControls2 Qt6::Widgets Qt6::Quick Qt6::Concurrent KF6::KCMUtilsQuick KF6::I18n)
target_compile_definitions(kcm_virtualizacao PRIVATE TRANSLATION_DOMAIN="kcm_virtualizacao")
install(FILES settings-som20.desktop DESTINATION ${KDE_INSTALL_DATADIR}/systemsettings/categories)
