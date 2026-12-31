# The sketches on the desktop: e.g. ./HelloWorld > hello.pdf
foreach(sketch
    CreatePDF/HelloWorld CreatePDF/Report CreatePDF/Images
    RenderPDF/ExtractText RenderPDF/Callbacks)
  get_filename_component(name ${sketch} NAME)
  arduino_sketch(${name} ${sketch}/${name}.ino LIBRARIES TinyPDF)
  target_sources(${name} PRIVATE desktop_main.cpp)
endforeach()
