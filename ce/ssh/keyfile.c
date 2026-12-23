#include "keyfile.h"

typedef struct {
	const unsigned char *next;
	unsigned long left;
} Reader;

static int read_u32(Reader *reader, unsigned long *value)
{
	const unsigned char *bytes = reader->next;

	if (reader->left < 4)
		return 0;
	*value = (unsigned long)bytes[0] << 24 | (unsigned long)bytes[1] << 16 |
	         (unsigned long)bytes[2] << 8 | bytes[3];
	reader->next += 4;
	reader->left -= 4;
	return 1;
}

static int read_string(Reader *reader, Reader *text)
{
	unsigned long size;

	if (!read_u32(reader, &size) || size > reader->left)
		return 0;
	text->next = reader->next;
	text->left = size;
	reader->next += size;
	reader->left -= size;
	return 1;
}

static int equals(const Reader *text, const char *name)
{
	unsigned long index;

	for (index = 0; index < text->left && name[index]; ++index)
		if (text->next[index] != (unsigned char)name[index])
			return 0;
	return index == text->left && !name[index];
}

int keyfile_rounds(const unsigned char *data, unsigned int size, unsigned long *rounds)
{
	/* The magic keeps its final zero. */
	static const char magic[] = "openssh-key-v1";
	Reader file, cipher, kdf, options, salt;
	unsigned int index;

	if (size < sizeof magic)
		return 0;
	for (index = 0; index < sizeof magic; ++index)
		if (data[index] != (unsigned char)magic[index])
			return 0;
	file.next = data + sizeof magic;
	file.left = size - sizeof magic;
	return read_string(&file, &cipher) && equals(&cipher, "aes256-ctr") &&
	       read_string(&file, &kdf) && equals(&kdf, "bcrypt") &&
	       read_string(&file, &options) && read_string(&options, &salt) && salt.left &&
	       read_u32(&options, rounds) && *rounds;
}
