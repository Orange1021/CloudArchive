import React, { createContext, useState, useContext, useCallback, useEffect } from 'react';
import { logoutUser, whoamiUser } from '../services/auth';

const AuthContext = createContext(null);

export const AuthProvider = ({ children }) => {
  const [user, setUser] = useState(() => {
    try {
      const saved = localStorage.getItem('user');
      return saved ? JSON.parse(saved) : null;
    } catch {
      return null;
    }
  });
  const [authReady, setAuthReady] = useState(false);

  const login = useCallback((userData) => {
    setUser(userData);
    localStorage.setItem('user', JSON.stringify(userData));
    setAuthReady(true);
  }, []);

  const clearLocalAuth = useCallback(() => {
    setUser(null);
    localStorage.removeItem('user');
    setAuthReady(true);
  }, []);

  const logout = useCallback(async () => {
    if (user && user.username && user.token) {
      try {
        await logoutUser(user);
      } catch (_) {
      }
    }
    clearLocalAuth();
  }, [user, clearLocalAuth]);

  useEffect(() => {
    let canceled = false;
    const bootstrap = async () => {
      if (!user || !user.username || !user.token) {
        if (!canceled) setAuthReady(true);
        return;
      }
      try {
        await whoamiUser(user);
      } catch (_) {
        if (!canceled) {
          setUser(null);
          localStorage.removeItem('user');
        }
      } finally {
        if (!canceled) setAuthReady(true);
      }
    };
    bootstrap();
    return () => {
      canceled = true;
    };
  }, [user]);

  return (
    <AuthContext.Provider value={{ user, login, logout, authReady }}>
      {children}
    </AuthContext.Provider>
  );
};

export const useAuth = () => useContext(AuthContext);
