// LMWTFY - Let Me Wikipedia That For You
// JavaScript für das Chat-Interface

let conversationHistory = [];
let debugEntries = []; // Speichert alle Debug-Einträge mit vollen Details

function getTimestamp() {
    return new Date().toLocaleTimeString('de-DE');
}

function getFullTimestamp() {
    return new Date().toISOString();
}

function escapeHtml(text) {
    const div = document.createElement('div');
    div.textContent = text;
    return div.innerHTML;
}

function formatMessage(text) {
    let escaped = escapeHtml(text);
    escaped = escaped.replace(/\n/g, '<br>');
    escaped = escaped.replace(/\*\*(.*?)\*\*/g, '<strong>$1</strong>');
    escaped = escaped.replace(/\*(.*?)\*/g, '<em>$1</em>');
    return escaped;
}

function truncateText(text, maxLength = 100) {
    if (text.length <= maxLength) return text;
    return text.substring(0, maxLength) + '...';
}

function addDebugEntry(type, content, metadata = {}) {
    const debugLog = document.getElementById('debug-log');
    if (!debugLog) return;
    
    const timestamp = getTimestamp();
    const fullTimestamp = getFullTimestamp();
    const entryId = debugEntries.length;
    
    // Vollständige Daten speichern
    debugEntries.push({
        id: entryId,
        type: type,
        content: content,
        timestamp: timestamp,
        fullTimestamp: fullTimestamp,
        metadata: metadata
    });
    
    const entry = document.createElement('div');
    entry.className = `wiki-debug-entry ${type}`;
    entry.dataset.entryId = entryId;
    entry.innerHTML = `
        <div class="wiki-debug-time">${timestamp}</div>
        <div class="wiki-debug-type">${type.replace('-', ' ')}</div>
        <div class="wiki-debug-content">${escapeHtml(truncateText(content, 150))}</div>
    `;
    
    // Hover-Tooltip
    entry.addEventListener('mouseenter', (e) => showTooltip(entryId, e));
    entry.addEventListener('mouseleave', hideTooltip);
    entry.addEventListener('mousemove', moveTooltip);
    
    // Klick für Modal (für sehr lange Inhalte)
    entry.addEventListener('click', () => showDebugDetails(entryId));
    entry.style.cursor = 'pointer';
    
    // Neuste Einträge oben - am Anfang einfügen
    debugLog.insertBefore(entry, debugLog.firstChild);
    
    // Kurze Pop-Animation
    requestAnimationFrame(() => entry.classList.add('visible'));
}

let tooltipTimeout = null;

function showTooltip(entryId, event) {
    const entry = debugEntries[entryId];
    if (!entry) return;
    
    // Tooltip erst nach kurzer Verzögerung zeigen
    tooltipTimeout = setTimeout(() => {
        hideTooltip(); // Alten entfernen
        
        const tooltip = document.createElement('div');
        tooltip.id = 'debug-tooltip';
        tooltip.className = 'wiki-tooltip';
        tooltip.innerHTML = `
            <div class="wiki-tooltip-header">${entry.type.toUpperCase().replace('-', ' ')}</div>
            <div class="wiki-tooltip-meta">
                <strong>Zeit:</strong> ${entry.fullTimestamp}<br>
                <strong>ID:</strong> ${entry.id}
            </div>
            <div class="wiki-tooltip-content">${escapeHtml(entry.content.substring(0, 500))}${entry.content.length > 500 ? '...\n\n[Klicken für vollständigen Inhalt]' : ''}</div>
        `;
        
        document.body.appendChild(tooltip);
        positionTooltip(event);
    }, 300);
}

function moveTooltip(event) {
    const tooltip = document.getElementById('debug-tooltip');
    if (tooltip) {
        positionTooltip(event);
    }
}

function positionTooltip(event) {
    const tooltip = document.getElementById('debug-tooltip');
    if (!tooltip) return;
    
    const x = event.clientX + 15;
    const y = event.clientY + 10;
    
    // Nicht über den Bildschirmrand hinaus
    const maxX = window.innerWidth - tooltip.offsetWidth - 20;
    const maxY = window.innerHeight - tooltip.offsetHeight - 20;
    
    tooltip.style.left = Math.min(x, maxX) + 'px';
    tooltip.style.top = Math.min(y, maxY) + 'px';
}

function hideTooltip() {
    if (tooltipTimeout) {
        clearTimeout(tooltipTimeout);
        tooltipTimeout = null;
    }
    const tooltip = document.getElementById('debug-tooltip');
    if (tooltip) tooltip.remove();
}

function showDebugDetails(entryId) {
    const entry = debugEntries[entryId];
    if (!entry) return;
    
    // Existierendes Modal entfernen
    const existingModal = document.getElementById('debug-modal');
    if (existingModal) existingModal.remove();
    
    const modal = document.createElement('div');
    modal.id = 'debug-modal';
    modal.className = 'wiki-modal-overlay';
    modal.innerHTML = `
        <div class="wiki-modal">
            <div class="wiki-modal-header">
                <span class="wiki-modal-title">${entry.type.toUpperCase().replace('-', ' ')}</span>
                <button class="wiki-modal-close" onclick="closeDebugModal()">×</button>
            </div>
            <div class="wiki-modal-body">
                <div class="wiki-modal-meta">
                    <strong>Zeitstempel:</strong> ${entry.fullTimestamp}<br>
                    <strong>Typ:</strong> ${entry.type}<br>
                    <strong>ID:</strong> ${entry.id}
                </div>
                <div class="wiki-modal-content-label">Inhalt:</div>
                <pre class="wiki-modal-content">${escapeHtml(entry.content)}</pre>
            </div>
        </div>
    `;
    
    modal.addEventListener('click', (e) => {
        if (e.target === modal) closeDebugModal();
    });
    
    document.body.appendChild(modal);
}

function closeDebugModal() {
    const modal = document.getElementById('debug-modal');
    if (modal) modal.remove();
}

function addMessage(role, content) {
    const messages = document.getElementById('chat-messages');
    if (!messages) return;
    
    const msg = document.createElement('div');
    msg.className = `wiki-message ${role}`;
    
    let roleLabel = 'System';
    if (role === 'user') roleLabel = 'Du';
    if (role === 'assistant') roleLabel = 'Wikipedia-KI';
    
    msg.innerHTML = `
        <div class="wiki-message-header">${roleLabel} · ${getTimestamp()}</div>
        <div class="wiki-message-content">${formatMessage(content)}</div>
    `;
    messages.appendChild(msg);
    messages.scrollTop = messages.scrollHeight;
}

function handleKeyPress(event) {
    if (event.key === 'Enter' && !event.shiftKey) {
        event.preventDefault();
        sendMessage();
    }
}

function resetSendButton() {
    const sendBtn = document.getElementById('send-btn');
    console.log('resetSendButton called, current state:', sendBtn ? sendBtn.disabled : 'btn not found');
    if (sendBtn) {
        sendBtn.disabled = false;
        sendBtn.textContent = 'Senden';
        console.log('Button reset complete, new state:', sendBtn.disabled);
    }
}

async function sendMessage() {
    const input = document.getElementById('user-input');
    const sendBtn = document.getElementById('send-btn');
    const message = input.value.trim();
    
    console.log('sendMessage called, message:', message, 'button disabled:', sendBtn.disabled);
    
    if (!message) {
        console.log('Empty message, returning');
        return;
    }
    if (sendBtn.disabled) {
        console.log('Button is disabled, returning');
        return;
    }
    
    // UI aktualisieren
    input.value = '';
    sendBtn.disabled = true;
    sendBtn.innerHTML = '<span class="wiki-loading"></span>';
    
    // Nachricht anzeigen
    addMessage('user', message);
    addDebugEntry('info', `Neue Nutzernachricht: "${message}"`);
    
    // Nachricht an Server senden
    conversationHistory.push({role: 'user', content: message});
    
    // Timeout für Button-Reset (Sicherheitsnetz)
    const buttonResetTimeout = setTimeout(() => {
        console.warn('Button reset by timeout');
        resetSendButton();
    }, 120000); // 2 Minuten max
    
    try {
        const response = await fetch('/chat', {
            method: 'POST',
            headers: {'Content-Type': 'application/json'},
            body: JSON.stringify({messages: conversationHistory})
        });
        
        if (!response.ok) {
            throw new Error(`HTTP ${response.status}`);
        }
        
        // SSE-Stream verarbeiten
        const reader = response.body.getReader();
        const decoder = new TextDecoder();
        let buffer = '';
        
        try {
            while (true) {
                const {value, done} = await reader.read();
                if (done) {
                    console.log('Stream ended normally');
                    break;
                }
                
                buffer += decoder.decode(value, {stream: true});
                
                // Events aus dem Buffer parsen
                const parts = buffer.split(/\n\n/);
                buffer = parts.pop() || '';
                
                for (const part of parts) {
                    if (!part.trim()) continue;
                    
                    const lines = part.split(/\n/);
                    let eventType = null;
                    let eventData = null;
                    
                    for (const line of lines) {
                        if (line.startsWith('event: ')) {
                            eventType = line.substring(7).trim();
                        } else if (line.startsWith('data: ')) {
                            try {
                                eventData = JSON.parse(line.substring(6));
                            } catch (e) {
                                console.error('JSON parse error:', e, line);
                            }
                        }
                    }
                    
                    if (eventType && eventData) {
                        handleSSEEvent(eventType, eventData);
                    }
                }
            }
        } finally {
            reader.releaseLock();
        }
        
        // Restlichen Buffer verarbeiten
        if (buffer.trim()) {
            const lines = buffer.split(/\n/);
            let eventType = null;
            let eventData = null;
            for (const line of lines) {
                if (line.startsWith('event: ')) {
                    eventType = line.substring(7).trim();
                } else if (line.startsWith('data: ')) {
                    try { eventData = JSON.parse(line.substring(6)); } catch (e) {}
                }
            }
            if (eventType && eventData) {
                handleSSEEvent(eventType, eventData);
            }
        }
        
        // Stream ist beendet - Button auf jeden Fall freigeben
        console.log('Stream complete, ensuring button reset');
        resetSendButton();
        
    } catch (error) {
        console.error('SendMessage error:', error);
        addMessage('system', `Verbindungsfehler: ${error.message}`);
        addDebugEntry('error', `Verbindungsfehler: ${error.message}`);
        conversationHistory.pop();
        // Bei Fehler Button freigeben
        resetSendButton();
    } finally {
        // Timeout aufräumen
        clearTimeout(buttonResetTimeout);
    }
}

function handleSSEEvent(eventType, data) {
    console.log('SSE Event:', eventType, data);
    switch (eventType) {
        case 'debug':
            addDebugEntry(data.type, data.content, data);
            break;
        case 'response':
            addMessage('assistant', data.content);
            conversationHistory.push({role: 'assistant', content: data.content});
            break;
        case 'error':
            addMessage('system', `Fehler: ${data.message}`);
            break;
        case 'done':
            addDebugEntry('info', 'Anfrage abgeschlossen');
            // Button sofort freigeben wenn done empfangen wird
            console.log('Done event received, resetting button');
            resetSendButton();
            break;
    }
}

function clearChat() {
    const messages = document.getElementById('chat-messages');
    if (messages) {
        messages.innerHTML = '';
    }
    conversationHistory = [];
    addDebugEntry('info', 'Chat-Verlauf gelöscht');
}

function clearDebug() {
    const debugLog = document.getElementById('debug-log');
    if (debugLog) {
        debugLog.innerHTML = '';
    }
    debugEntries = [];
}

// ESC-Taste schließt Modal
document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') closeDebugModal();
});

// Initialisierung
document.addEventListener('DOMContentLoaded', function() {
    addDebugEntry('info', 'LMWTFY gestartet – Bereit für Anfragen');
    
    const input = document.getElementById('user-input');
    if (input) {
        input.focus();
    }
});
