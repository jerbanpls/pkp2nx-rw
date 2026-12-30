// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

/** A folder the player picked, read and written the way Android allows it: only that folder, and only with the player's yes. */
class PickedFolder(private val resolver: ContentResolver, private val tree: Uri) {
    data class Entry(val id: String, val name: String, val folder: Boolean, val size: Long)

    val top: Entry = entry(DocumentsContract.getTreeDocumentId(tree))

    private fun uri(id: String): Uri = DocumentsContract.buildDocumentUriUsingTree(tree, id)

    private fun query(uri: Uri): List<Entry> {
        val columns = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE)
        val found = mutableListOf<Entry>()
        val rows = resolver.query(uri, columns, null, null, null) ?: throw IOException("the folder cannot be read")
        rows.use {
            while (it.moveToNext()) {
                found += Entry(it.getString(0), it.getString(1).orEmpty(), it.getString(2) == Document.MIME_TYPE_DIR, it.getLong(3))
            }
        }
        return found
    }

    private fun entry(id: String): Entry = query(uri(id)).firstOrNull() ?: throw IOException("the folder is gone")

    fun list(folder: Entry): List<Entry> =
        query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, folder.id)).sortedBy { it.name }

    fun child(folder: Entry, name: String): Entry? = list(folder).firstOrNull { it.name.equals(name, ignoreCase = true) }

    fun read(file: Entry): InputStream = resolver.openInputStream(uri(file.id)) ?: throw IOException("${file.name} cannot be read")

    fun write(file: Entry): OutputStream = resolver.openOutputStream(uri(file.id), "wt") ?: throw IOException("${file.name} cannot be written")

    fun makeFolder(parent: Entry, name: String): Entry = make(parent, name, Document.MIME_TYPE_DIR)

    fun makeFile(parent: Entry, name: String): Entry = make(parent, name, "application/octet-stream")

    private fun make(parent: Entry, name: String, type: String): Entry {
        val made = DocumentsContract.createDocument(resolver, uri(parent.id), type, name) ?: throw IOException("$name cannot be made")
        return entry(DocumentsContract.getDocumentId(made))
    }

    fun rename(file: Entry, name: String) {
        DocumentsContract.renameDocument(resolver, uri(file.id), name)
    }

    fun delete(file: Entry) {
        DocumentsContract.deleteDocument(resolver, uri(file.id))
    }

    /** What the file has now, for a check after writing. */
    fun size(file: Entry): Long = entry(file.id).size
}
