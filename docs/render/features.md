# Supported PDF Features

The renderer supports:

- Documents up to PDF 1.7 with (compressed) object tables; damaged files are repaired if possible
- Paths, lines, dashes, clipping, transparency, axial and radial gradients
- TrueType, CFF, OpenType and Type 3 fonts
- Images with 1 to 16 bits, inline images, masks and transparency
- Gray, RGB, CMYK, Lab, ICC (approximated), indexed and separation colors
- Forms and annotations, rotated pages

## Not Supported

- Encrypted documents
- Embedded Type 1 fonts: a built-in font is used instead
- Chinese, Japanese and Korean fonts with predefined encodings, vertical text
- Tiling patterns and other gradients, blend modes, transparency masks for groups
- Progressive and CMYK JPEG, JPEG 2000, JBIG2 and fax images
- Hidden layers: they are displayed

Use `warnings()` or the logger to find out if a page is affected: see "Errors and Warnings" in [Rendering Documents](documents.md).
